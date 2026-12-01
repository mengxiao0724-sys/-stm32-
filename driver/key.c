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
#include "stm32f10x.h"
#include "key.h"


/* ============ 硬件连接（改按键引脚只改这四个宏） ============
 * 两只按键都是：内部上拉输入，按键另一端接 GND，按下读到低电平。
 * 模块化的三针按键板（VCC/GND/OUT）也能用：VCC 不接，OUT 接引脚，GND 接 GND。
 *
 *   KEY1（加减加 / 确认）  PB12
 *   KEY2（减 / 直接保存）  PB13
 *
 * 【本工程已被占用的引脚，别选】
 *   PA2/PA3  ESP32 串口        PA4      LCD CS
 *   PA5/PA7  SPI SCK/MOSI      PA13/14  SWD 调试
 *   PB0/PB1  LCD RES/DC        PB6/PB7  MPU6050 软 I2C
 *   PB10     LCD 背光 BLK      PC13     板载 LED
 *   PB5      蜂鸣器 TIM3_CH2   PA0      光敏(预留)
 *   PA15/PB3/PB4 默认是 JTAG，要用得先关 JTAG，不建议
 *   PC14/PC15    板上有 32.768k 晶振时不可用
 *
 * 其余空闲脚：PB8、PB9、PB11、PB14、PB15、PA1、PA6、PA8~PA12
 * ========================================================== */
#define KEY1_PORT       GPIOB
#define KEY1_PIN        GPIO_Pin_12

#define KEY2_PORT       GPIOB
#define KEY2_PIN        GPIO_Pin_13

/* 机械按键抖动一般在 5~20ms，连续 20ms 电平一致才认账 */
#define KEY_DEBOUNCE_MS 20U
/* 低于这个时间的按下视为抖动毛刺，直接丢弃 */
#define KEY_MIN_PRESS_MS 30U


/* 每个按键一份独立状态，两只按键互不干扰 */
typedef struct
{
    GPIO_TypeDef *port;
    uint16_t      pin;
    bool          stable_down;
    bool          last_raw;
    bool          long_sent;
    bool          inited;
    uint32_t      raw_change_ms;
    uint32_t      press_ms;
} key_obj_t;


static key_obj_t key_a = { KEY1_PORT, KEY1_PIN, false, false, false, false, 0, 0 };
static key_obj_t key_b = { KEY2_PORT, KEY2_PIN, false, false, false, false, 0, 0 };


static bool key_read_raw(const key_obj_t *k)
{
    return (GPIO_ReadInputDataBit(k->port, k->pin) == Bit_RESET) ? true : false;
}

static void key_obj_init(key_obj_t *k)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    GPIO_InitStructure.GPIO_Pin = k->pin;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;    /* 内部上拉，松开为高 */
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(k->port, &GPIO_InitStructure);

    /* 初始状态直接对齐当前电平，避免上电瞬间被当成一次按下 */
    k->stable_down = key_read_raw(k);
    k->last_raw = k->stable_down;
    k->raw_change_ms = 0;
    k->press_ms = 0;
    k->long_sent = false;
    k->inited = true;
}

void key_init(void)
{
    /* 两只按键可能落在不同端口，两个时钟都打开，多开不影响 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    key_obj_init(&key_a);
    key_obj_init(&key_b);
}

bool key_is_down(void)
{
    return key_a.stable_down;
}

bool key2_is_down(void)
{
    return key_b.stable_down;
}

static key_event_t key_obj_scan(key_obj_t *k, uint32_t now_ms)
{
    bool raw;

    if (!k->inited)
    {
        key_obj_init(k);
    }

    raw = key_read_raw(k);

    /* 记录原始电平变化时刻 */
    if (raw != k->last_raw)
    {
        k->last_raw = raw;
        k->raw_change_ms = now_ms;
    }

    /* 电平稳定超过消抖时间才更新"公认状态" */
    if ((raw != k->stable_down) && ((uint32_t)(now_ms - k->raw_change_ms) >= KEY_DEBOUNCE_MS))
    {
        k->stable_down = raw;

        if (k->stable_down)
        {
            k->press_ms = now_ms;
            k->long_sent = false;
        }
        else
        {
            /* 松开：没报过长按、且按住时间够长，才算一次短按 */
            uint32_t held = now_ms - k->press_ms;

            k->long_sent = false;
            if ((held >= KEY_MIN_PRESS_MS) && (held < KEY_LONG_MS))
            {
                return KEY_EVENT_SHORT;
            }
        }
    }

    /* 按住跨过长按阈值，立刻上报一次（不等松开，手感更跟手） */
    if (k->stable_down && !k->long_sent &&
        ((uint32_t)(now_ms - k->press_ms) >= KEY_LONG_MS))
    {
        k->long_sent = true;
        return KEY_EVENT_LONG;
    }

    return KEY_EVENT_NONE;
}

key_event_t key_scan(uint32_t now_ms)
{
    return key_obj_scan(&key_a, now_ms);
}

key_event_t key2_scan(uint32_t now_ms)
{
    return key_obj_scan(&key_b, now_ms);
}
