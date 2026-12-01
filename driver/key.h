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

#ifndef __KEY_H__
#define __KEY_H__


#include <stdbool.h>
#include <stdint.h>


/* 长按判定时间（毫秒） */
#define KEY_LONG_MS     800U


typedef enum
{
    KEY_EVENT_NONE = 0,   /* 无事件 */
    KEY_EVENT_SHORT,      /* 短按：按下后 800ms 内松开 */
    KEY_EVENT_LONG,       /* 长按：按住超过 800ms，在跨过阈值的那一刻产生一次 */
} key_event_t;


/* 按键一端接引脚，一端接 GND，内部上拉，按下为低电平；
 * KEY1 = PB12，KEY2 = PB13 */
void key_init(void);
bool key_is_down(void);
bool key2_is_down(void);

/* 非阻塞扫描，建议每 10ms 调一次；now_ms 传主循环的 1ms 计数 */
key_event_t key_scan(uint32_t now_ms);

/* 第二只按键的扫描，规则与 key_scan 完全相同 */
key_event_t key2_scan(uint32_t now_ms);


#endif /* __KEY_H__ */
