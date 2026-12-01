/*
 * MIT License
 *
 * Copyright (c) 2023 梅花嵌入式
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "stm32f10x.h"
#include "st7735.h"
#include "stfonts.h"
#include "rtc.h"
#include "led.h"
#include "key.h"
#include "buzzer.h"
#include "alarm.h"


/* ============ 闹钟参数 ============
 * 设置页 30 秒无操作自动保存并退出，防止误入设置后卡在里面。
 * 铃声循环 3 遍（约 45 秒）仍没人按键，就自动停，不会一直响。 */
#define ALARM_SET_TIMEOUT_MS   (30UL * 1000UL)
#define ALARM_MAX_LOOPS        3U
#define ALARM_TRIGGER_WINDOW_S 5U


typedef enum
{
    PAGE_MAIN = 0,      /* 时钟主界面 */
    PAGE_SET_HOUR,      /* 设置小时 */
    PAGE_SET_MIN,       /* 设置分钟 */
} alarm_page_t;


/* 已保存的闹钟 */
static uint8_t alarm_hour;
static uint8_t alarm_min;
static bool    alarm_enabled;

/* 编辑中的副本，长按确认才写回上面三个变量 */
static uint8_t edit_hour;
static uint8_t edit_min;

static alarm_page_t page;
static bool         ringing;
static bool         fired_this_minute;   /* 本分钟已响过，避免同一次闹钟反复触发 */
static uint32_t     last_action_ms;
static bool         need_repaint;
static uint32_t     led_next_ms;
static bool         led_state;
static bool         ring_page_drawn;


/* ---------------- 屏幕绘制 ---------------- */

/**
 * @brief 画设置页
 *
 * @note 布局（128x128）：标题 y=2，大号时间 y=20（占 20~68），
 *       当前编辑项的白色下划线 y=70，按键提示 y=76，开关状态 y=96，超时提示 y=110。
 *       "08:30" 五个字符各 24px 宽，从左到右分别是 4/28/52/76/100，
 *       所以小时下划线 x=4 宽 48，分钟下划线 x=76 宽 48。
 */
static void draw_set_page(void)
{
    char str[16];
    uint16_t color;

    st7735_fill_screen(ST7735_BLACK);

    st7735_write_string(0, 2, "SET ALARM", &font_ascii_8x16, ST7735_YELLOW, ST7735_BLACK);

    snprintf(str, sizeof(str), "%02d:%02d", edit_hour, edit_min);
    st7735_write_string(4, 20, str, &font_time_24x48, ST7735_WHITE, ST7735_BLACK);

    /* 下划线标出正在调的那一项 */
    if (page == PAGE_SET_HOUR)
    {
        st7735_fill_rect(4, 70, 48, 3, ST7735_CYAN);
    }
    else
    {
        st7735_fill_rect(76, 70, 48, 3, ST7735_CYAN);
    }

    /* 按键提示：8x16 字体一行 16 个字符，加减放一行，长按动作放最底行 */
    st7735_write_string(0, 76, "K1:+1 K2:-1", &font_ascii_8x16, ST7735_WHITE, ST7735_BLACK);

    color = alarm_enabled ? ST7735_GREEN : ST7735_RED;
    snprintf(str, sizeof(str), "ALARM %s", alarm_enabled ? "ON" : "OFF");
    st7735_write_string(0, 96, str, &font_ascii_8x16, color, ST7735_BLACK);

    if (page == PAGE_SET_HOUR)
    {
        st7735_write_string(0, 110, "HOLD>NEXT", &font_ascii_8x16, ST7735_BLUE, ST7735_BLACK);
    }
    else
    {
        st7735_write_string(0, 110, "HOLD>SAVE", &font_ascii_8x16, ST7735_BLUE, ST7735_BLACK);
    }
}

/**
 * @brief 画响铃页（只在刚开始响时画一次，不反复刷屏）
 */
static void draw_ring_page(void)
{
    char str[16];

    st7735_fill_screen(ST7735_BLACK);
    st7735_write_string(16, 24, "ALARM!", &font_temper_16x32, ST7735_RED, ST7735_BLACK);

    /* 24x48 字体每字符 24px，5 个字符共 120px，从 x=4 起正好塞满一屏 */
    snprintf(str, sizeof(str), "%02d:%02d", alarm_hour, alarm_min);
    st7735_write_string(4, 62, str, &font_time_24x48, ST7735_YELLOW, ST7735_BLACK);

    st7735_write_string(0, 110, "PRESS ANY KEY", &font_ascii_8x16, ST7735_WHITE, ST7735_BLACK);
}

/**
 * @brief 时钟页右上角的闹钟标记
 *
 * @note 位置选在 (68,0)：日期串 "24-10-18" 占 0~64，"A" 占 68~76，
 *       天气温度从 78 开始，正好塞进这 12px 空隙，不会和任何已有内容重叠。
 */
void alarm_draw_indicator(void)
{
    if (alarm_enabled)
    {
        st7735_write_string(68, 0, "A", &font_ascii_8x16, ST7735_YELLOW, ST7735_BLACK);
    }
    else
    {
        st7735_fill_rect(68, 0, 8, 16, ST7735_BLACK);
    }
}


/* ---------------- 页面切换 ---------------- */

static void enter_set_page(void)
{
    /* 进入设置页时，从上次保存的闹钟时间开始调（初始 07:00） */
    edit_hour = alarm_hour;
    edit_min  = alarm_min;

    page = PAGE_SET_HOUR;
    last_action_ms = 0;   /* 由 task 里用当前时刻重置 */
    draw_set_page();
}

static void exit_set_page(bool save)
{
    if (save)
    {
        alarm_hour = edit_hour;
        alarm_min = edit_min;
        alarm_enabled = true;    /* 设完就默认打开，符合"设了就该响"的直觉 */
    }

    page = PAGE_MAIN;
    st7735_fill_screen(ST7735_BLACK);
    need_repaint = true;
}

static void start_ring(void)
{
    ringing = true;
    ring_page_drawn = false;
    led_state = true;
    led_on();
    led_next_ms = 0;
    buzzer_melody_start();
}

static void stop_ring(void)
{
    ringing = false;
    buzzer_melody_stop();
    led_off();
    page = PAGE_MAIN;
    st7735_fill_screen(ST7735_BLACK);
    need_repaint = true;
    alarm_draw_indicator();
}


/* ---------------- 定时检查 ---------------- */

/**
 * @brief 到点判定
 *
 * @note  以"时:分"匹配，且只在当前分钟的前 5 秒内触发，这样：
 *        1. 同一分钟内不会重复触发（fired_this_minute 双保险）；
 *        2. 开机时如果恰好停在闹钟那一分钟的第 40 秒，不会莫名其妙突然响。
 */
static void alarm_check(void)
{
    rtc_date_t date;
    bool match;

    rtc_get_date(&date);

    match = alarm_enabled &&
            (date.hour == alarm_hour) &&
            (date.minute == alarm_min);

    if (match)
    {
        if (!fired_this_minute && (date.second <= ALARM_TRIGGER_WINDOW_S))
        {
            fired_this_minute = true;
            start_ring();
        }
    }
    else
    {
        fired_this_minute = false;
    }
}


/* ---------------- 对外接口 ---------------- */

void alarm_init(void)
{
    key_init();
    buzzer_init();

    alarm_hour = 7;
    alarm_min = 0;
    alarm_enabled = false;

    page = PAGE_MAIN;
    ringing = false;
    fired_this_minute = false;
    need_repaint = false;
    ring_page_drawn = false;
}

bool alarm_needs_repaint(void)
{
    bool r = need_repaint;

    need_repaint = false;
    return r;
}

bool alarm_task(uint32_t now_ms)
{
    static uint32_t check_next_ms;
    static bool     check_inited;
    key_event_t     ev;
    key_event_t     ev2;

    /* 旋律推进必须每 10ms 都跑，不能因为界面忙就停 */
    buzzer_melody_task(now_ms);

    ev  = key_scan(now_ms);
    ev2 = key2_scan(now_ms);

    /* ---------- 响铃中：任意按键停止 ---------- */
    if (ringing)
    {
        if (!ring_page_drawn)
        {
            ring_page_drawn = true;
            draw_ring_page();
        }

        /* 蜂鸣器旁边同步闪灯，静音环境下也能看出在闹 */
        if ((int32_t)(now_ms - led_next_ms) >= 0)
        {
            led_next_ms = now_ms + 250UL;
            led_state = !led_state;
            led_set(led_state);
        }

        /* 任意一只按键按下都停铃 */
        if ((ev != KEY_EVENT_NONE) || (ev2 != KEY_EVENT_NONE))
        {
            stop_ring();
            return true;    /* 这一拍仍然别让主程序画，避免抢屏 */
        }

        if (buzzer_melody_loops() >= ALARM_MAX_LOOPS)
        {
            stop_ring();
            return true;
        }

        return true;
    }

    /* ---------- 到点检查：200ms 一次足够 ----------
     * 放在设置页之前判，这样正在调闹钟的时候到点也能正常响，
     * 不会因为用户停在设置页就把这一次闹钟漏掉。 */
    if (!check_inited)
    {
        check_inited = true;
        check_next_ms = now_ms;
    }
    if ((int32_t)(now_ms - check_next_ms) >= 0)
    {
        check_next_ms = now_ms + 200UL;
        alarm_check();
        if (ringing)
        {
            return true;
        }
    }

    /* ---------- 设置页 ---------- */
    if (page != PAGE_MAIN)
    {
        if (last_action_ms == 0)
        {
            last_action_ms = now_ms;
        }

        /* ---- K1 短按：当前位 +1 ---- */
        if (ev == KEY_EVENT_SHORT)
        {
            last_action_ms = now_ms;

            if (page == PAGE_SET_HOUR)
            {
                edit_hour = (uint8_t)((edit_hour + 1U) % 24U);
            }
            else
            {
                edit_min = (uint8_t)((edit_min + 1U) % 60U);
            }
            draw_set_page();
        }
        /* ---- K2 短按：当前位 -1（0 减 1 回卷到最大值） ---- */
        else if (ev2 == KEY_EVENT_SHORT)
        {
            last_action_ms = now_ms;

            if (page == PAGE_SET_HOUR)
            {
                edit_hour = (edit_hour == 0U) ? 23U : (uint8_t)(edit_hour - 1U);
            }
            else
            {
                edit_min = (edit_min == 0U) ? 59U : (uint8_t)(edit_min - 1U);
            }
            draw_set_page();
        }
        /* ---- K1 长按：小时 -> 分钟 -> 保存 ---- */
        else if (ev == KEY_EVENT_LONG)
        {
            last_action_ms = now_ms;

            if (page == PAGE_SET_HOUR)
            {
                page = PAGE_SET_MIN;
                draw_set_page();
            }
            else
            {
                exit_set_page(true);
            }
        }
        /* ---- K2 长按：直接保存退出 ---- */
        else if (ev2 == KEY_EVENT_LONG)
        {
            last_action_ms = now_ms;
            exit_set_page(true);
        }
        else if ((uint32_t)(now_ms - last_action_ms) >= ALARM_SET_TIMEOUT_MS)
        {
            /* 30 秒无操作：自动保存并退出 */
            exit_set_page(true);
        }

        return true;
    }

    /* ---------- 主界面：处理按键 ---------- */
    if (ev == KEY_EVENT_SHORT)
    {
        enter_set_page();
        last_action_ms = now_ms;
        return true;
    }
    if (ev == KEY_EVENT_LONG)
    {
        alarm_enabled = !alarm_enabled;
        alarm_draw_indicator();
    }

    return false;
}
