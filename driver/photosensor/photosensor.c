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
#include "main.h"          /* delay_us / delay_ms */
#include "photosensor.h"


/* ==========================================================================
 * 光敏电阻（LDR）采样 —— ADC1 通道 0 / PA0
 *
 * 典型接法（分压）：
 *      3.3V ──[ 光敏电阻 GL5528 ]──┬── PA0
 *                                 └──[ 10kΩ ]── GND
 *
 *   光越强 -> 光敏电阻越小 -> PA0 电压越高 -> ADC 值越大。
 *
 * 【如果你的接法是反过来的】（LDR 在下、固定电阻在上，即光越强 ADC 越小），
 *   把 PHOTO_INVERT 改成 1 即可，不需要改别的地方。
 *
 * 【怎么确认极性】上电后用手电筒照一下传感器，看屏幕背光是否变亮：
 *   变亮 = 极性正确；变暗 = 把 PHOTO_INVERT 改成 1。
 * ========================================================================== */
#define PHOTO_INVERT        0

#define PHOTO_ADC           ADC1
#define PHOTO_ADC_CH        ADC_Channel_0   /* PA0 = ADC1_IN0 */
#define PHOTO_ADC_GPIO      GPIOA
#define PHOTO_ADC_PIN       GPIO_Pin_0

/* 多次采样求平均，抑制电源纹波和工频干扰 */
#define PHOTO_SAMPLES       8

/* 单次转换超时循环次数（12MHz ADCCLK 下 239.5 周期约 21us，留足余量） */
#define PHOTO_CONV_TIMEOUT  100000U

/* ADC 校准超时循环次数（校准本身约 7us，这个值只是"防止永久卡死"的保险丝） */
#define PHOTO_CAL_TIMEOUT   200000U

/* 判定"光敏电阻真的接上了"的采样极差门限（LSB）。
 * 真正接了分压电阻的模拟输入很稳，8 次采样极差通常只有几个 LSB；
 * 没接/虚焊的浮空脚是高阻，会拾取工频与开关噪声，极差动辄几百上千。 */
#define PHOTO_SPREAD_MAX    300


static bool photo_ready;    /* 初始化完成标志 */


/**
 * @brief 初始化光敏电阻采样通道
 *
 * @return true 初始化成功
 *
 * @note  分压电阻一般是 10k~100k 级别，属于高阻源，所以采样时间用最长的
 *        239.5 个周期，让采样电容充分充电，否则读数会明显偏低且跳变。
 */
bool photosensor_init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    ADC_InitTypeDef ADC_InitStructure;
    uint32_t timeout;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_ADC1, ENABLE);

    /* PA0 模拟输入 */
    GPIO_InitStructure.GPIO_Pin = PHOTO_ADC_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(PHOTO_ADC_GPIO, &GPIO_InitStructure);

    /* ADCCLK = PCLK2 / 6 = 72 / 6 = 12MHz（手册要求不超过 14MHz） */
    RCC_ADCCLKConfig(RCC_PCLK2_Div6);

    ADC_StructInit(&ADC_InitStructure);
    ADC_InitStructure.ADC_Mode = ADC_Mode_Independent;
    ADC_InitStructure.ADC_ScanConvMode = DISABLE;
    ADC_InitStructure.ADC_ContinuousConvMode = DISABLE;     /* 单次转换，用一次启一次 */
    ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
    ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
    ADC_InitStructure.ADC_NbrOfChannel = 1;
    ADC_Init(PHOTO_ADC, &ADC_InitStructure);

    ADC_RegularChannelConfig(PHOTO_ADC, PHOTO_ADC_CH, 1, ADC_SampleTime_239Cycles5);

    ADC_Cmd(PHOTO_ADC, ENABLE);

    /* 【关键修正】RM0008 要求：ADON 置位后必须等 tSTAB(≥1us) 才能启动校准。
     * 冷上电瞬间模拟部分还没稳定，不等这一步，校准标志可能一直不置位，
     * 下面的 while 就会永久卡住 —— 表现就是"上电黑屏、按复位才正常"。
     * 按复位时 VDD 早已稳定，所以一次就过，这就是冷/热启动表现不同的根源。 */
    delay_us(10);

    /* ADC 必须先校准，否则零点有几十个 LSB 的偏差。
     * 两个等待都加超时：初始化路径上绝不允许无限等待，
     * 否则传感器坏掉/焊接不良会让整机连屏幕都起不来。 */
    ADC_ResetCalibration(PHOTO_ADC);
    timeout = PHOTO_CAL_TIMEOUT;
    while (ADC_GetResetCalibrationStatus(PHOTO_ADC) == SET)
    {
        if (--timeout == 0U)
        {
            photo_ready = false;
            return false;
        }
    }

    ADC_StartCalibration(PHOTO_ADC);
    timeout = PHOTO_CAL_TIMEOUT;
    while (ADC_GetCalibrationStatus(PHOTO_ADC) == SET)
    {
        if (--timeout == 0U)
        {
            photo_ready = false;
            return false;
        }
    }

    photo_ready = true;
    return true;
}

/**
 * @brief 读取一次 ADC 原始值
 *
 * @return 0 ~ 4095
 */
static uint16_t photosensor_read_once(void)
{
    uint32_t timeout = PHOTO_CONV_TIMEOUT;

    ADC_SoftwareStartConvCmd(PHOTO_ADC, ENABLE);

    while (ADC_GetFlagStatus(PHOTO_ADC, ADC_FLAG_EOC) == RESET)
    {
        if (--timeout == 0)
        {
            return 0;
        }
    }

    /* 读 DR 会自动清 EOC 标志 */
    return ADC_GetConversionValue(PHOTO_ADC);
}

/**
 * @brief 多次采样求平均，得到原始 ADC 值
 *
 * @return 0 ~ 4095
 */
uint16_t photosensor_read_raw(void)
{
    uint32_t sum = 0;

    if (!photo_ready)
    {
        return 0;
    }

    for (uint8_t i = 0; i < PHOTO_SAMPLES; i++)
    {
        sum += photosensor_read_once();
    }

    return (uint16_t)(sum / PHOTO_SAMPLES);
}

/**
 * @brief 读取环境光强度百分比
 *
 * @return 0（全黑）~ 100（很亮）
 */
uint8_t photosensor_read_percent(void)
{
    uint32_t pct;

    if (!photo_ready)
    {
        return 0;
    }

    pct = ((uint32_t)photosensor_read_raw() * 100U + 2047U) / 4095U;

#if (PHOTO_INVERT == 1)
    pct = 100U - pct;
#endif

    if (pct > 100U)
    {
        pct = 100U;
    }

    return (uint8_t)pct;
}

/**
 * @brief 判断光敏电阻是否真的接在 PA0 上
 *
 * @return true 已接（读数稳定），false 未接/虚焊/接错（读数剧烈跳动）
 *
 * @note  为什么要这个自检：PA0 浮空时 ADC 读数趋近 0，主程序会误判为"环境全黑"，
 *        把背光压到最低档，屏幕看起来就像坏的。有了这个判断，接不上时自动退回
 *        固定亮度，而不是把屏幕调成黑的。用户自己也能从屏幕提示立刻知道线没焊好。
 */
bool photosensor_is_connected(void)
{
    uint16_t min = 4095;
    uint16_t max = 0;
    uint16_t v;
    uint8_t i;

    if (!photo_ready)
    {
        return false;
    }

    for (i = 0; i < PHOTO_SAMPLES; i++)
    {
        v = photosensor_read_once();
        if (v < min)
        {
            min = v;
        }
        if (v > max)
        {
            max = v;
        }
    }

    return (bool)((uint16_t)(max - min) < PHOTO_SPREAD_MAX);
}
