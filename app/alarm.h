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

#ifndef __ALARM_H__
#define __ALARM_H__


#include <stdbool.h>
#include <stdint.h>


/* 初始化按键与蜂鸣器（需在 st7735_init 之后调用，不涉及屏幕绘制） */
void alarm_init(void);

/**
 * @brief 闹钟任务，建议每 10ms 调用一次
 *
 * @param now_ms 主循环的 1ms 计数
 * @return true 表示闹钟界面正在占用屏幕，主程序此时不要刷新时钟/天气
 */
bool alarm_task(uint32_t now_ms);

/**
 * @brief 闹钟界面退出后，主界面需要整屏重绘一次
 *
 * @return true 需要重绘（读取后自动清除）
 */
bool alarm_needs_repaint(void);

/* 在时钟页右上角画闹钟开/关标记，整屏刷新后调用一次即可 */
void alarm_draw_indicator(void);


#endif /* __ALARM_H__ */
