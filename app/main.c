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

#include <stdbool.h>    /* 用尖括号<>引用标准库用 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "stm32f10x.h"  /* 用双引号""引用自定义库 */
#include "main.h"
#include "led.h"
#include "rtc.h"
#include "timer.h"
#include "esp_at.h"
#include "mpu6050.h"
#include "st7735.h"
#include "stfonts.h"
#include "stimage.h"
#include "weather.h"
#include "alarm.h"
#include "buzzer.h"


/* WIFI名称 */
static const char *wifi_ssid = "Xiaomi Pad 5";
/* WIFI密码 */
static const char *wifi_password = "bbtequ2e928myvp";
/* 心知天气获取本地天气的URL链接
 * 【注意】key 和 WiFi 密码目前硬编码在源码里，代码外传等于凭据外传。
 *        正式产品建议挪到独立配置文件，或改由配网流程下发。
 */
static const char *weather_uri = "https://api.seniverse.com/v3/weather/now.json?key=S4xCmuofA2R-s71Q0&location=foshan&language=en&unit=c";

/* 任务周期（毫秒） */
#define LCD_PERIOD_MS       (100UL)                 /* 时间刷新 */
#define TEMPER_PERIOD_MS    (1000UL)                /* 环境温度刷新 */
#define SNTP_PERIOD_MS      (60UL * 60UL * 1000UL)  /* 校时成功后的下一次校时间隔：1 小时 */
#define WEATHER_PERIOD_MS   (10UL * 60UL * 1000UL)  /* 天气获取成功后的下一次间隔：10 分钟 */
#define RETRY_PERIOD_MS     (30UL * 1000UL)         /* 失败后的重试间隔 */
#define NET_RECONNECT_FAILS 5                        /* 连续失败多少次后尝试重连 WiFi */

/* 天气图标尺寸（见 app/icon 目录下的图标数组） */
#define WEATHER_ICON_W      48
#define WEATHER_ICON_H      48
#define WEATHER_ICON_X      0
#define WEATHER_ICON_Y      16

/* 运行计数器，每 1ms 自增1 */
volatile uint32_t runms;
/* 显示屏待显示内容的Y坐标 */
static uint32_t disp_height;
/* 联网连续失败计数，用于触发 WiFi 重连 */
static uint8_t net_fail_count;
/* 最近一次成功的天气数据：闹钟界面退出后要整屏重绘，
 * 靠这份缓存立刻把天气温度/城市/图标补回来，不用等下一次 10 分钟刷新 */
static weather_t last_weather;
static bool      weather_ok;


/**
 * @brief 1ms定时器回调，提供毫秒计数值给主程序使用
 *
 * @note  【改进】原来这里在超过 24 小时时把计数器清零，是为了配合“取模”调度；
 *         现在调度改成“到期时间 + 差值比较”，32 位计数器自然回绕（约 49.7 天）
 *         反而是合法的；清零会在回绕点让所有任务的时间判断短路，所以去掉。 */
static void timer_elapsed_callback(void)
{
    runms++;
}

/**
 * @brief 判断某个到期时间是否已经到达（对 uint32 回绕安全）
 *
 * @param now 当前毫秒计数
 * @param deadline 目标时刻
 * @return true 已到达 */
static bool time_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

/**
 * @brief 在屏幕上追加一行开机日志
 *
 * @param text 日志文本
 * @param color 文字颜色
 *
 * @note  【改进】原来 disp_height 只加不减，日志超过屏幕高度就会画到屏外；
 *         这里越界时回卷到顶部，至少保证信息不会画丢。 */
static void lcd_log(const char *text, uint16_t color)
{
    uint16_t fh = font_ascii_8x16.height;

    if (disp_height + fh > ST7735_HEIGHT)
    {
        disp_height = 0;
    }

    st7735_write_string(0, disp_height, text, &font_ascii_8x16, color, ST7735_BLACK);
    disp_height += fh;
}

/**
 * @brief 致命错误处理：屏幕提示 + 心跳灯闪烁，便于现场定位
 *
 * @param stage 出错阶段
 *
 * @note  【改进】原来失败一次就 "while(1);" 死循环，板子现场既不响应也不闪灯，
 *         外人看不出卡在哪一步。现在 LED 闪烁说明“程序还活着，只是初始化失败”。
 */
static void fatal_error(const char *stage)
{
    lcd_log(stage, ST7735_RED);
    lcd_log("Failed!!!", ST7735_RED);

    while (1)
    {
        led_toggle();
        delay_ms(200);
    }
}

/**
 * @brief 初始化wifi模块，并显示初始化信息在屏幕上
 *
 */
static void wifi_init(void)
{
    /* ST7735 LCD屏幕打印Init ESP32...日志 */
    lcd_log("Init ESP32...", ST7735_WHITE);
    /* 1、初始化ESP32_AT功能，主要是初始化主控和ESP32C3模块之间的串口 */
    if (!esp_at_init())
    {
        fatal_error("Init ESP32");
    }

    lcd_log("Init WIFI...", ST7735_WHITE);
    /* 2、初始化esp32的wifi模块，设置wifi为station模式 */
    if (!esp_at_wifi_init())
    {
        fatal_error("Init WIFI");
    }

    lcd_log("Connect WIFI...", ST7735_WHITE);
    /* 3、配置esp32模块的wifi ssid和passwd，让esp32连接到wifi */
    if (!esp_at_wifi_connect(wifi_ssid, wifi_password))
    {
        fatal_error("Connect WIFI");
    }

    lcd_log("Sync Time...", ST7735_WHITE);
    /* 4、设置esp32的sntp模块，sntp是ntp（Network Time Protocol）的简化版，用来进行时钟同步，
     *    从互联网上获取当前的年月日时分秒 */
    if (!esp_at_sntp_init())
    {
        fatal_error("Sync Time");
    }
}

/**
 * @brief 大小写无关的子串查找
 *
 * @param s 被查找字符串
 * @param key 关键字（按小写给出）
 * @return true 包含该关键字
 */
static bool text_contains_ci(const char *s, const char *key)
{
    size_t klen;

    if (s == NULL || key == NULL)
    {
        return false;
    }

    klen = strlen(key);
    if (klen == 0)
    {
        return false;
    }

    for (; *s != '\0'; s++)
    {
        size_t i = 0;

        while (i < klen)
        {
            char a = s[i];
            char b = key[i];

            /* s[i] 已经读到 '\0' 时 a 不等于 b，循环自然退出，不会越界 */
            if (a >= 'A' && a <= 'Z')
            {
                a = (char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z')
            {
                b = (char)(b - 'A' + 'a');
            }
            if (a != b)
            {
                break;
            }
            i++;
        }

        if (i == klen)
        {
            return true;
        }
    }

    return false;
}

/**
 * @brief 根据天气描述挑选图标
 *
 * @param w 天气数据
 * @return 匹配到的图标，没有匹配返回 NULL
 *
 * @note  【改进】原来是用 strcmp 对 "Cloudy"/"Clear"/... 做精确比较，
 *         心知返回 "Sunny"、“Partly Cloudy”、“Light Rain”、“Thundershower”
 *         这类说法时就完全匹配不上，晴天反而退化成显示英文文字。
 *         这里改成“关键字包含”匹配并覆盖常见同义说法；
 *         顺序上先判雪再判雨（sleet 归雪更直观）。 */
static const st_image_t *weather_icon_select(const weather_t *w)
{
    const char *t;

    if (w == NULL)
    {
        return NULL;
    }
    t = w->weather;

    if (text_contains_ci(t, "snow") || text_contains_ci(t, "sleet") || text_contains_ci(t, "hail"))
        return &icon_weather_xue;

    if (text_contains_ci(t, "rain") || text_contains_ci(t, "shower") ||
        text_contains_ci(t, "storm") || text_contains_ci(t, "drizzle"))
        return &icon_weather_yu;

    if (text_contains_ci(t, "overcast"))
        return &icon_weather_yin;

    if (text_contains_ci(t, "cloud"))
        return &icon_weather_duoyun;

    if (text_contains_ci(t, "wind") || text_contains_ci(t, "gale") ||
        text_contains_ci(t, "typhoon") || text_contains_ci(t, "hurricane"))
        return &icon_weather_feng;

    if (text_contains_ci(t, "clear") || text_contains_ci(t, "sunny") || text_contains_ci(t, "fair"))
        return &icon_weather_qing;

    return NULL;
}

/**
 * @brief 把天气数据画到屏幕上
 *
 * @param w 天气数据
 */
static void weather_render(const weather_t *w)
{
    const st_image_t *img = weather_icon_select(w);
    char str[48];

    if (img != NULL)
    {
        st7735_draw_image(WEATHER_ICON_X, WEATHER_ICON_Y, img->width, img->height, img->data);
    }
    else
    {
        /* 【改进】匹配不到图标时先清掉图标区域，
         * 否则上一次的图标会残留在屏幕下半部分 */
        st7735_fill_rect(WEATHER_ICON_X, WEATHER_ICON_Y,
                         WEATHER_ICON_W, WEATHER_ICON_H, ST7735_BLACK);
        snprintf(str, sizeof(str), "%.*s", ST7735_WIDTH / 8 - 1, w->weather);
        st7735_write_string(WEATHER_ICON_X, WEATHER_ICON_Y, str,
                            &font_ascii_8x16, ST7735_YELLOW, ST7735_BLACK);
    }

    /* 显示天气温度 */
    snprintf(str, sizeof(str), "%sC", w->temperature);
    st7735_write_string(78, 0, str, &font_temper_16x32, ST7735_BLUE, ST7735_BLACK);

    /* 显示城市名（沿用你新加的位置：右下角第三行） */
    if (w->name[0] != '\0')
    {
        snprintf(str, sizeof(str), "%s", w->name);
        st7735_write_string(78, 48, str, &font_ascii_8x16, ST7735_WHITE, ST7735_BLACK);
    }
}

/**
 * @brief 刷新屏幕上的日期与时间
 *
 */
static void lcd_show_datetime(void)
{
    rtc_date_t date;
    char str[16];

    rtc_get_date(&date);

    /* 样例：2024年10月18日则显示成 24-10-18 */
    snprintf(str, sizeof(str), "%02d-%02d-%02d", date.year % 100, date.month, date.day);
    st7735_write_string(0, 0, str, &font_ascii_8x16, ST7735_WHITE, ST7735_BLACK);

    /* 样例：12:34，并且中间的":"每 2s 闪烁一次 */
    snprintf(str, sizeof(str), "%02d%s%02d", date.hour, (date.second & 1) ? " " : ":", date.minute);
    st7735_write_string(0, 78, str, &font_time_24x48, ST7735_CYAN, ST7735_BLACK);
}

/**
 * @brief 主程序入口
 *
 * @return main程序不应返回
 */
int main(void)
{
    bool rtc_ok;
    uint32_t last_runms;
    uint32_t next_lcd;
    uint32_t next_temper;
    uint32_t next_sntp;
    uint32_t next_weather;
    char str[32];

    /* 初始化board，配置中断优先级分组，启动外设时钟，复位后备域 */
    board_lowlevel_init();

    /* 第一时间把蜂鸣器引脚钉到静音电平：
     * 复位到 buzzer_init() 之间引脚是悬空的，三针模块会误判成触发，
     * 表现为"插电就响"，而且会一直响到重新上电。 */
    buzzer_hold_silence();

    led_init();

    /* rtc本地时钟用于本地获取当前年月日时分秒，不用每次都从sntp获取 */
    rtc_ok = rtc_init();

    /* 定时器2配置为1ms周期触发，即每1ms执行一次timer_elapsed_callback回调函数 */
    timer_init(1000);
    timer_elapsed_register(timer_elapsed_callback);
    timer_start();

    /* MPU6050 只用作板载温度计，初始化失败不影响时钟功能，故不当作致命错误 */
    (void)mpu6050_init();

    st7735_init();

    st7735_fill_screen(ST7735_BLACK);

    /* 闹钟的按键和蜂鸣器：纯 GPIO/定时器初始化，不涉及屏幕 */
    alarm_init();

    /* 显示开机提示语，并更新显示屏显示下一行内容的Y坐标 */
    lcd_log("Initializing...", ST7735_WHITE);
    delay_ms(500);  /* 延迟500ms，LCD显示每一条语句慢一点，用户体验更好 */

    /* RTC 时钟源没起来时要明确告知，否则用户只会看到 1970 年的错误时间 */
    if (!rtc_ok)
    {
        lcd_log("RTC Clock Error", ST7735_RED);
    }

    lcd_log("Wait ESP32...", ST7735_WHITE);
    delay_ms(1500);

    wifi_init();

    /* 开机准备流程完毕，显示一个绿色的Ready后，稍微等500ms让用户看清Ready文字，进入主页面 */
    lcd_log("Ready", ST7735_GREEN);
    delay_ms(500);

    /* 清屏，开机日志内容不用显示了 */
    st7735_fill_screen(ST7735_BLACK);
    alarm_draw_indicator();

    /* 所有任务首次都立即执行 */
    last_runms = runms;
    next_lcd = 0;
    next_temper = 0;
    next_sntp = 0;
    next_weather = 0;

    while (1)
    {
        uint32_t now;
        bool     alarm_ui = false;

        /* 等下一个 1ms 节拍：没有新节拍时进入睡眠等 TIM2 中断唤醒，
         * 比原来 72MHz 全速空转省电得多 */
        if (runms == last_runms)
        {
            __WFI();
            continue;
        }
        last_runms = runms;
        now = runms;

        /* ---------- 0) 闹钟：按键扫描 + 铃声推进 + 到点判定 ----------
         * 这里是 1ms 调一次：按键消抖本身就按时间戳算，调用频率越高越跟手，
         * GPIO 读取开销可以忽略。返回值是“闹钟界面占了屏幕”。
         */
        alarm_ui = alarm_task(now);

        /* 闹钟界面退出后整屏重绘一次：时钟、温度、天气全部补回来 */
        if (!alarm_ui && alarm_needs_repaint())
        {
            alarm_draw_indicator();
            if (weather_ok)
            {
                /* 用缓存重绘天气，不用等下一次 10 分钟的网络刷新 */
                weather_render(&last_weather);
            }
            next_lcd = 0;
            next_temper = 0;
        }

        /* 闹钟设置页/响铃页占用屏幕期间，主界面暂停刷新，避免两个画面互相覆盖 */
        if (!alarm_ui)
        {
            /* ---------- 1) 屏幕时间：100ms 一次 ---------- */
            if (time_reached(now, next_lcd))
            {
                next_lcd = now + LCD_PERIOD_MS;
                lcd_show_datetime();
            }

            /* ---------- 2) 环境温度：1s 一次，顺带心跳灯 ---------- */
            if (time_reached(now, next_temper))
            {
                float temper;

                next_temper = now + TEMPER_PERIOD_MS;

                /* 环境温度从mpu6050读取 ^_^ */
                temper = mpu6050_read_temper();
                snprintf(str, sizeof(str), "%5.1fC", temper);
                st7735_write_string(78, 32, str, &font_ascii_8x16, ST7735_GREEN, ST7735_BLACK);

                /* 心跳灯：正常运行 1s 翻转一次；灯不闪说明程序卡住了 */
                led_toggle();
            }

            /* ---------- 3) 联网校时：成功后 1 小时一次，失败 30s 后重试 ---------- */
            if (time_reached(now, next_sntp))
            {
                uint32_t ts = 0;

                /* 【改进】原代码没判断 esp_at_get_time 的返回值就把 ts 写进 RTC，
                 *         失败时 ts 是未初始化值，屏幕会跳到 1970 年或更离谱的时间。
                 */
                if (esp_at_get_time(&ts))
                {
                    /* esp32从sntp服务器读取当前时间（UTC），换算成东八区后校准 RTC */
                    rtc_set_timestamp(ts + 8 * 60 * 60);
                    next_sntp = now + SNTP_PERIOD_MS;
                }
                else
                {
                    next_sntp = now + RETRY_PERIOD_MS;
                }
            }

            /* ---------- 4) 天气：成功后 10 分钟一次，失败 30s 后重试 ---------- */
            if (time_reached(now, next_weather))
            {
                const char *rsp = NULL;
                weather_t weather;

                /* 【改进】1. 先判 HTTP 是否成功，失败就不解析垃圾数据；
                 *         2. 解析失败也不绘制，避免屏幕出现半截乱码；
                 *         3. 失败后固定 30s 退避，而不是原来每次循环都重试，
                 *            否则断网时每 10 秒就发起一次 10 秒超时的请求，屏幕一直卡住。
                 */
                if (esp_at_get_http(weather_uri, &rsp, NULL, 10000) &&
                    weather_parse(rsp, &weather))
                {
                    /* 缓存一份，闹钟界面退出后可以立刻重绘 */
                    last_weather = weather;
                    weather_ok = true;

                    weather_render(&weather);
                    next_weather = now + WEATHER_PERIOD_MS;
                    net_fail_count = 0;
                }
                else
                {
                    next_weather = now + RETRY_PERIOD_MS;

                    /* 【改进】原代码只在开机时连一次 WiFi，路由器重启或信号断开后
                     * 就再也回不来了，屏幕上的天气会一直停在旧值。
                     * 这里连续失败 5 次（约 2.5 分钟）就重新发起一次连接，实现自愈。
                     */
                    if (++net_fail_count >= NET_RECONNECT_FAILS)
                    {
                        net_fail_count = 0;
                        (void)esp_at_wifi_connect(wifi_ssid, wifi_password);
                    }
                }
            }
        }
    }
}
