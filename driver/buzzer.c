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
#include "buzzer.h"


/* ============ 硬件连接（改蜂鸣器引脚只改这四个宏） ============
 * PB5 = TIM3_CH2（部分重映射后的引脚，见 buzzer_init 里的 PinRemap）。
 * 【注意】TIM3_CH2 的默认引脚是 PA7，而 PA7 是 LCD 的 SPI1_MOSI，
 *        所以绝不能在 PA7 上用 TIM3_CH2，必须重映射到 PB5。
 * 如果 PB5 已被占用，可改用 PA6(TIM3_CH1 默认映射，无需 remap)，
 * 但注意 PB0/PB1 在这里已经是 LCD 的 RES 和 DC。
 * 无源蜂鸣器的一端接 PB5，另一端接 GND；蜂鸣器电流超过 20mA 时
 * 请用 S8050 三极管驱动，不要直接挂在 IO 上。
 * ============================================================== */
#define BUZZER_PORT     GPIOB
#define BUZZER_PIN      GPIO_Pin_5
#define BUZZER_TIM      TIM3
#define BUZZER_OC_CH    TIM_Channel_2

/* 定时器计数频率：1MHz，则 ARR = 1000000 / f - 1，1Hz 分辨率足够覆盖音频段 */
#define BUZZER_TIM_HZ   1000000UL

/* ============ 蜂鸣器触发极性 ============
 * 现象对照：如果"上电还没到时间就一直响"，说明模块是低电平触发，
 *          而 buzzer_off() 把 PB5 拉成了低电平 —— 对它来说就是"一直在响"。
 *   1 = 低电平触发（三针模块 VCC/GND/IO 最常见这种）：空闲 PB5 为高
 *   0 = 高电平触发（裸蜂鸣器接 GND、三极管驱动）：空闲 PB5 为低
 * 改反了的表现：上电就响 / 该响的时候不响，把 0 和 1 对调即可。
 * ====================================== */
#define BUZZER_ACTIVE_LOW   1

/* 小星星：每拍时长与音符之间的断音时间 */
#define MELODY_BEAT_MS  300U
#define MELODY_GAP_MS   25U


/* C 大调一个八度，中央 C（C5 = 523Hz）起 */
#define N_C5    523U
#define N_D5    587U
#define N_E5    659U
#define N_F5    698U
#define N_G5    784U
#define N_A5    880U

typedef struct
{
    uint16_t freq;    /* 0 = 休止符 */
    uint8_t  beats;   /* 持续几拍，1 拍 = MELODY_BEAT_MS */
} melody_note_t;

/* 小星星（Twinkle Twinkle Little Star）
 *   |1 1 5 5|6 6 5 -|4 4 3 3|2 2 1 -|
 *   |5 5 4 4|3 3 2 -|5 5 4 4|3 3 2 -|
 *   |1 1 5 5|6 6 5 -|4 4 3 3|2 2 1 -|
 */
static const melody_note_t star_melody[] =
{
    {N_C5, 1}, {N_C5, 1}, {N_G5, 1}, {N_G5, 1}, {N_A5, 1}, {N_A5, 1}, {N_G5, 2},
    {N_F5, 1}, {N_F5, 1}, {N_E5, 1}, {N_E5, 1}, {N_D5, 1}, {N_D5, 1}, {N_C5, 2},

    {N_G5, 1}, {N_G5, 1}, {N_F5, 1}, {N_F5, 1}, {N_E5, 1}, {N_E5, 1}, {N_D5, 2},
    {N_G5, 1}, {N_G5, 1}, {N_F5, 1}, {N_F5, 1}, {N_E5, 1}, {N_E5, 1}, {N_D5, 2},

    {N_C5, 1}, {N_C5, 1}, {N_G5, 1}, {N_G5, 1}, {N_A5, 1}, {N_A5, 1}, {N_G5, 2},
    {N_F5, 1}, {N_F5, 1}, {N_E5, 1}, {N_E5, 1}, {N_D5, 1}, {N_D5, 1}, {N_C5, 2},
};

#define MELODY_NOTE_COUNT   (sizeof(star_melody) / sizeof(star_melody[0]))


static volatile bool     melody_playing;
static uint16_t          melody_index;
static uint32_t          melody_deadline_ms;
static bool              melody_in_gap;
static bool              melody_need_note;
static uint8_t           melody_loops;


void buzzer_hold_silence(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_InitStructure.GPIO_Pin = BUZZER_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BUZZER_PORT, &GPIO_InitStructure);

#if BUZZER_ACTIVE_LOW
    GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);      /* 低触发：高电平 = 静音 */
#else
    GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);    /* 高触发：低电平 = 静音 */
#endif
}

void buzzer_init(void)
{
    GPIO_InitTypeDef        GPIO_InitStructure;
    TIM_TimeBaseInitTypeDef TIM_TimeBaseStructure;
    TIM_OCInitTypeDef       TIM_OCInitStructure;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB | RCC_APB2Periph_AFIO, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);

    /* ---------- 【根因修复】TIM3_CH2 必须先重映射到 PB5 ----------
     * TIM3_CH2 的默认引脚是 PA7，而 PA7 在本工程里是 LCD 的 SPI1_MOSI。
     * 之前只把 PB5 配成 AF_PP 却没做重映射，结果：
     *   1) TIM3 的 1kHz 方波被灌到 PA7 上，把 SPI 数据线顶死，
     *      屏幕收不到任何有效数据 -> 整屏黑（但 MCU 活着，灯还在闪）；
     *   2) PB5 没接到任何外设，AF_PP 下等于悬空，
     *      三针蜂鸣器模块被误判成触发 -> 插电就响。
     * 部分重映射：CH1->PB4、CH2->PB5、CH3->PB0、CH4->PB1。
     * 这里只用 CH2，不碰 PB4，所以不需要关 JTAG。 */
    GPIO_PinRemapConfig(GPIO_PartialRemap_TIM3, ENABLE);

    /* 先把引脚钉成"静音电平"，再切复用。
     * 复位到 buzzer_init() 跑起来之间引脚是浮空的，
     * 三针模块的 IO 悬空时既可能被读成高、也可能被读成低，
     * 只要落进"触发"那一侧，就是"插电就响"。 */
    buzzer_hold_silence();

    /* 复用推挽输出，交给 TIM3_CH2 驱动 */
    GPIO_InitStructure.GPIO_Pin = BUZZER_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BUZZER_PORT, &GPIO_InitStructure);

    /* 计数器时钟压到 1MHz；ARR 先给个 1kHz，等 tone() 再改 */
    TIM_TimeBaseStructure.TIM_Prescaler = (uint16_t)(SystemCoreClock / BUZZER_TIM_HZ) - 1U;
    TIM_TimeBaseStructure.TIM_Period = (uint16_t)(BUZZER_TIM_HZ / 1000U) - 1U;
    TIM_TimeBaseStructure.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseStructure.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseStructure.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(BUZZER_TIM, &TIM_TimeBaseStructure);

    TIM_OCInitStructure.TIM_OCMode = TIM_OCMode_PWM1;
    TIM_OCInitStructure.TIM_OutputState = TIM_OutputState_Enable;
    TIM_OCInitStructure.TIM_Pulse = 0;
    /* PWM1 模式下 CCR=0 输出的是"无效电平"：极性 High 时无效=低，极性 Low 时无效=高。
     * 低触发模块要求的"空闲为高"正好由 TIM_OCPolarity_Low 给出。 */
#if BUZZER_ACTIVE_LOW
    TIM_OCInitStructure.TIM_OCPolarity = TIM_OCPolarity_Low;
#else
    TIM_OCInitStructure.TIM_OCPolarity = TIM_OCPolarity_High;
#endif
    TIM_OC2Init(BUZZER_TIM, &TIM_OCInitStructure);

    /* 预装载打开，改 ARR/CCR 在下个周期生效，避免改频率时出现半个畸形脉冲 */
    TIM_OC2PreloadConfig(BUZZER_TIM, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(BUZZER_TIM, ENABLE);
    TIM_Cmd(BUZZER_TIM, ENABLE);

    buzzer_off();
}

void buzzer_tone(uint16_t freq_hz)
{
    uint32_t period;

    if (freq_hz == 0U)
    {
        buzzer_off();
        return;
    }

    period = BUZZER_TIM_HZ / freq_hz;
    if (period < 2U)
    {
        period = 2U;
    }
    if (period > 65536U)
    {
        period = 65536U;
    }

    TIM_SetAutoreload(BUZZER_TIM, (uint16_t)(period - 1U));
    /* 50% 占空比方波，无源蜂鸣器在这个占空比下最响 */
    TIM_SetCompare2(BUZZER_TIM, (uint16_t)(period / 2U));
}

void buzzer_off(void)
{
    /* 占空比给 0 就是静态电平，无源蜂鸣器不响，也不会长期通过直流 */
    TIM_SetCompare2(BUZZER_TIM, 0);
}

void buzzer_melody_start(void)
{
    melody_index = 0;
    melody_in_gap = false;
    melody_need_note = true;   /* 第一次 task 进来就起音 */
    melody_loops = 0;
    melody_playing = true;
    buzzer_off();
}

void buzzer_melody_stop(void)
{
    melody_playing = false;
    melody_need_note = false;
    melody_in_gap = false;
    buzzer_off();
}

bool buzzer_melody_busy(void)
{
    return melody_playing;
}

uint8_t buzzer_melody_loops(void)
{
    return melody_loops;
}

void buzzer_melody_task(uint32_t now_ms)
{
    if (!melody_playing)
    {
        return;
    }

    /* 起音：把当前音符送进定时器，并算出它该响到什么时候 */
    if (melody_need_note)
    {
        uint16_t f = star_melody[melody_index].freq;

        melody_need_note = false;
        if (f != 0U)
        {
            buzzer_tone(f);
        }
        melody_deadline_ms = now_ms + (uint32_t)MELODY_BEAT_MS * star_melody[melody_index].beats;
        return;
    }

    if ((int32_t)(now_ms - melody_deadline_ms) < 0)
    {
        return;
    }

    if (!melody_in_gap)
    {
        /* 这个音该结束了：断音一小段，让相邻同音也能听出分隔 */
        buzzer_off();
        melody_in_gap = true;
        melody_deadline_ms = now_ms + MELODY_GAP_MS;
        return;
    }

    /* 断音结束，取下一个音符 */
    melody_in_gap = false;
    melody_index++;

    if (melody_index >= MELODY_NOTE_COUNT)
    {
        melody_loops++;     /* 一遍唱完，从头再来 */
        melody_index = 0;
    }

    melody_need_note = true;
}
