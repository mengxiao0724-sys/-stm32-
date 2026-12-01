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
#include <string.h>
#include "weather.h"

/* 示例输入：
 * +HTTPCGET:261,{"results":[{"location":{"id":"WTEMH46Z5N09","name":"Hefei","country":"CN","path":"Hefei,Hefei,Anhui,China","timezone":"Asia/Shanghai","timezone_offset":"+08:00"},"now":{"text":"Cloudy","code":"4","temperature":"36"},"last_update":"2024-08-26T16:20:13+08:00"}]}
 *
 * OK
 */

/**
 * @brief 从 JSON 里取一个字符串字段的值
 *
 * @param data JSON 数据
 * @param key 字段名，例如 text
 * @param out 输出缓冲
 * @param size 缓冲大小
 * @return true 找到并拷贝成功
 *
 * @note 相比原来的"strstr + 手动偏移 + strncpy"三段式，这里把
 *       "拼模式串 / 找起点 / 找结尾 / 长度截断 / 补 '\\0'" 收在一个函数里，
 *       三个字段的解析逻辑不再重复，也不会再出现漏补 '\\0' 的情况。
 */
static bool json_get_string(const char *data, const char *key, char *out, size_t size)
{
    char pattern[24];
    const char *p;
    const char *q;
    size_t len;

    if (data == NULL || key == NULL || out == NULL || size == 0)
    {
        return false;
    }

    /* 拼出 "\"key\":\""，例如 "\"text\":\"" */
    if (snprintf(pattern, sizeof(pattern), "\"%s\":\"", key) >= (int)sizeof(pattern))
    {
        return false;
    }

    p = strstr(data, pattern);
    if (p == NULL)
    {
        return false;
    }
    p += strlen(pattern);

    q = strchr(p, '"');
    if (q == NULL)
    {
        return false;
    }

    len = (size_t)(q - p);
    if (len >= size)
    {
        len = size - 1;
    }

    memcpy(out, p, len);
    out[len] = '\0';

    return true;
}

bool weather_parse(const char *data, weather_t *weather)
{
    if (data == NULL || weather == NULL)
    {
        return false;
    }

    /* 先整体清零，避免解析失败时结构体里留着上一次的旧值 */
    memset(weather, 0, sizeof(weather_t));

    /* 1. 天气文本 text */
    if (!json_get_string(data, "text", weather->weather, sizeof(weather->weather)))
    {
        return false;
    }

    /* 2. 温度 temperature（字符串型，例如 "36"） */
    if (!json_get_string(data, "temperature", weather->temperature, sizeof(weather->temperature)))
    {
        return false;
    }

    /* 3. 城市 name（location.name 在 now 之前出现，取第一个即可） */
    if (!json_get_string(data, "name", weather->name, sizeof(weather->name)))
    {
        /* 城市名属于"锦上添花"的信息，取不到不影响主流程，
         * 这里不再像原来那样直接 return false */
        weather->name[0] = '\0';
    }

    /* 4. 天气编码 code：用于挑选图标，比文本可靠 */
    if (!json_get_string(data, "code", weather->code, sizeof(weather->code)))
    {
        weather->code[0] = '\0';
    }

    return true;
}
