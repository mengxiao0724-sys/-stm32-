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

#ifndef __BUZZER_H__
#define __BUZZER_H__


#include <stdbool.h>
#include <stdint.h>


/* 【注意】必须是"无源"蜂鸣器（passive buzzer，内部无振荡电路）。
 * 有源蜂鸣器内部自带振荡器，给电就固定音高响，无法改变频率，
 * 也就放不出小星星这种带旋律的铃声。 */
void buzzer_init(void);

/* 只把蜂鸣器引脚钉到静音电平，不启动定时器。
 * 在 main() 最前面调用一次，消除"上电到 buzzer_init() 之间引脚悬空"导致的误响。 */
void buzzer_hold_silence(void);

/* 输出指定频率的方波，freq_hz = 0 表示静音 */
void buzzer_tone(uint16_t freq_hz);

/* 立即静音 */
void buzzer_off(void);

/* 开始循环播放内置铃声（小星星），非阻塞 */
void buzzer_melody_start(void);
void buzzer_melody_stop(void);

/* 旋律状态机，需要在主循环里周期性调用（建议 10ms 一次） */
void buzzer_melody_task(uint32_t now_ms);

/* 是否正在播放 */
bool buzzer_melody_busy(void);

/* 已经播完的完整遍数（用于"响 N 遍后自动停"） */
uint8_t buzzer_melody_loops(void);


#endif /* __BUZZER_H__ */
