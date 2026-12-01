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

#ifndef __PHOTOSENSOR_H__
#define __PHOTOSENSOR_H__


#include <stdbool.h>
#include <stdint.h>


/* 初始化 ADC1 通道 0（PA0），上电后调用一次 */
bool photosensor_init(void);

/* 读取原始 ADC 值：0 ~ 4095 */
uint16_t photosensor_read_raw(void);

/* 读取环境光强度：0 ~ 100（已做过极性处理与标定取整） */
uint8_t photosensor_read_percent(void);

/* 自检：光敏电阻是否真的接在 PA0 上（false 表示没接/虚焊，调用方不要按"全黑"处理） */
bool photosensor_is_connected(void);


#endif /* __PHOTOSENSOR_H__ */
