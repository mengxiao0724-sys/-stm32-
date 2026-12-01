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

#include "stm32f10x.h"


void board_lowlevel_init(void)
{
    /* 【改进】配置 NVIC 优先级分组：2 位抢占优先级 + 2 位子优先级。
     * 原代码注释里写了"配置中断组"，但实际没有调用 NVIC_PriorityGroupConfig，
     * 复位默认是 Group0（0 位抢占优先级），此时各驱动里设置的 PreemptionPriority=5
     * 完全不起作用，USART2/DMA/TIM2 之间无法嵌套，长中断会拖住短中断。
     * 注意：这句必须在外设初始化、任何中断使能之前执行。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    /* 启用外设时钟，一行一个看起来更清晰 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_BKP, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

    /* 允许RTC模块访问，RTC和后备域属同一个电源域 */
    PWR_BackupAccessCmd(ENABLE);
    /* 复位后备域访问寄存器，因为按下复位按键后，MCU复位了，但后备域控制寄存器不会复位，因此这里手动复位 */
    BKP_DeInit();

    /* 【改进】RTC 时钟源（LSE/LSI）的启动与等待已移到 rtc_init() 中统一管理，
     * 避免"这里启动 LSI、那里按 LSE 分频"的错配。 */
}
