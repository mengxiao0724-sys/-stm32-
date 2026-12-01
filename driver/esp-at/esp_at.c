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
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include "main.h"
#include "esp_usart.h"
#include "esp_at.h"


/* 串口接收缓存给4K大小 */
#define RX_BUFFER_SIZE  4096

/* 预留 1 字节给结尾的 '\0'，保证 rsp 可以当 C 字符串直接使用 */
#define RX_DATA_MAX     (RX_BUFFER_SIZE - 1)

#define RX_RESULT_OK    0   /* AT命令返回OK */
#define RX_RESULT_ERROR 1   /* AT命令返回ERROR */
#define RX_RESULT_FAIL  2   /* 数据接收错误，缓存区满/超时 */


static uint8_t rxdata[RX_BUFFER_SIZE];  /* 接收缓存 */
static uint32_t rxlen;  /* 接收数据长度 */
static bool rxready;  /* rxready=true允许接收数据，防止异常数据进入rxdata */
static uint8_t rxresult; /* 接收结果 */


/**
 * @brief 判断缓存尾部是否是 "\r\nOK\r\n"
 *
 * @note  调用前已确认最后两个字节是 "\r\n"，所以 OK 位于 rxlen-4 / rxlen-3
 */
static bool rx_tail_is_ok(void)
{
    return (rxlen >= 4) &&
           (rxdata[rxlen - 4] == 'O') &&
           (rxdata[rxlen - 3] == 'K');
}

/**
 * @brief 判断缓存尾部是否是 "\r\nERROR\r\n"
 *
 * @note  【改进】原代码这里判的是 rxdata[rxlen-5..rxlen-1]，
 *        其中最后两个字节其实是 '\r' '\n'，条件永远不成立，
 *        导致模块回 ERROR 时不会立即返回，而要白白等满超时。
 *        这里改为检查 rxlen-7 .. rxlen-3 这 5 个字节。
 */
static bool rx_tail_is_error(void)
{
    return (rxlen >= 7) &&
           (rxdata[rxlen - 7] == 'E') &&
           (rxdata[rxlen - 6] == 'R') &&
           (rxdata[rxlen - 5] == 'R') &&
           (rxdata[rxlen - 4] == 'O') &&
           (rxdata[rxlen - 3] == 'R');
}

/**
 * @brief 串口接收回调函数
 *
 * @param data 串口接收到的数据
 */
static void on_usart_received(uint8_t data)
{
    /* 接收数据标志位为false，不接收数据，只有MCU发了AT命令后，才会开启rxready准备接收数据 */
    if (!rxready)
    {
        return;
    }

    /* 接收数据长度必须小于缓存区大小（留 1 字节给 '\0'） */
    if (rxlen < RX_DATA_MAX)
    {
        /* 接收数据 */
        rxdata[rxlen++] = data;
    }
    else
    {
        /* 缓存区满，接收失败 */
        rxresult = RX_RESULT_FAIL;
        rxready = false;
        rxdata[RX_DATA_MAX] = '\0';
        return;
    }

    /* 判断是否接收到换行符，表示数据接收完毕 */
    if (data == '\n')
    {
        /* 判断接收换行符是否为\r\n */
        if (rxlen >= 2 && rxdata[rxlen - 2] == '\r')
        {
            /* 【改进】无论成败都补上字符串结束符，让上层可以直接 strstr/snprintf */
            rxdata[rxlen] = '\0';

            if (rx_tail_is_ok())
            {
                /* AT命令执行成功 */
                rxresult = RX_RESULT_OK;
                rxready = false;
            }
            else if (rx_tail_is_error())
            {
                /* AT命令返回ERROR，表示AT命令执行失败 */
                rxresult = RX_RESULT_ERROR;
                rxready = false;
            }
        }
    }
}

/**
 * @brief 初始化esp32的at通信模块，包括串口初始化、AT命令执行结果回调函数注册
 *
 * @return true 初始化成功
 * @return false 初始化失败
 */
bool esp_at_init(void)
{
    /* rxready=false，不接收数据 */
    rxready = false;
    rxlen = 0;
    rxdata[0] = '\0';

    /* 初始化串口2，波特率115200，PA2 PA3 */
    esp_usart_init();
    /* 注册串口接收回调函数 */
    esp_usart_receive_register(on_usart_received);

    /* 发送复位esp32命令，重置esp32 */
    return esp_at_reset();
}

/**
 * @brief 发送AT命令到esp32
 *
 * @param cmd AT命令字符串
 * @param rsp AT命令执行结果
 * @param length AT命令执行结果长度
 * @param timeout AT命令执行超时时间
 * @return true AT命令执行成功
 * @return false AT命令执行失败
 */
bool esp_at_send_command(const char *cmd, const char **rsp, uint32_t *length, uint32_t timeout)
{
    if (cmd == NULL)
    {
        return false;
    }

    rxlen = 0;  /* rxlen=0，接收数据长度清零 */
    rxresult = RX_RESULT_FAIL; /* rxresult=RX_RESULT_FAIL，先预置接收结果失败 */
    rxdata[0] = '\0';   /* 立即封住上一个命令的残留数据 */
    rxready = true; /* rxready=true，准备接收数据 */

    /* 通过串口发送AT命令 */
    esp_usart_write_string(cmd);
    esp_usart_write_string("\r\n");

    /* 等待AT命令执行结果 */
    while (rxready && timeout--)
    {
        delay_ms(1);
    }
    rxready = false; /* rxready=false，无论接收成功or失败or超时，都不再接收数据了 */

    /* 超时或缓冲区满时，把残余数据丢弃并封口，避免脏数据影响下一次解析 */
    if (rxlen <= RX_DATA_MAX)
    {
        rxdata[rxlen] = '\0';
    }
    else
    {
        rxlen = RX_DATA_MAX;
        rxdata[rxlen] = '\0';
    }

    /* 如果rsp不为空，将接收到的数据返回 */
    if (rsp)
    {
        *rsp = (const char *)rxdata;
    }
    if (length)
    {
        *length = rxlen;
    }

    return rxresult == RX_RESULT_OK;
}

/**
 * @brief 发送数据到esp32
 *
 * @param data 待发送的数据
 * @param length 待发送数据的长度
 * @return true 发送成功
 * @return false 发送失败（不会出现失败情况）
 */
bool esp_at_send_data(const uint8_t *data, uint32_t length)
{
    esp_usart_write_data((uint8_t *)data, length);

    return true;
}

/**
 * @brief 复位esp32
 *
 * @return true 复位成功
 * @return false 复位失败
 */
bool esp_at_reset(void)
{
    /* 复位esp32命令 */
    if (!esp_at_send_command("AT+RESTORE", NULL, NULL, 2000))
    {
        return false;
    }
    delay_ms(2000); /* 等待esp32重启 */

    /* 关闭回显 */
    if (!esp_at_send_command("ATE0", NULL, NULL, 1000))
    {
        return false;
    }

    /* 关闭配置储存 */
    if (!esp_at_send_command("AT+SYSSTORE=0", NULL, NULL, 1000))
    {
        return false;
    }

    return true;
}

/**
 * @brief 初始化esp32的wifi模块，设置为station模式
 *
 * @return true 初始化成功
 * @return false 初始化失败
 */
bool esp_at_wifi_init(void)
{
    /* 设置为station模式 */
    if (!esp_at_send_command("AT+CWMODE=1", NULL, NULL, 1000))
    {
        return false;
    }

    return true;
}

/**
 * @brief 连接wifi
 *
 * @param ssid wifi名称
 * @param pwd wifi密码
 * @return true 连接成功
 * @return false 连接失败
 */
bool esp_at_wifi_connect(const char *ssid, const char *pwd)
{
    char cmd[128];

    if (ssid == NULL || pwd == NULL)
    {
        return false;
    }

    /* 【改进】缓冲区放大到 128，避免 SSID+密码较长时被 snprintf 悄悄截断后连不上 */
    snprintf(cmd, sizeof(cmd), "AT+CWJAP=\"%s\",\"%s\"", ssid, pwd);
    if (!esp_at_send_command(cmd, NULL, NULL, 15000))
    {
        return false;
    }

    return true;
}

/**
 * @brief 获取http数据
 *
 * @param url http地址
 * @param rsp http响应数据
 * @param length http响应数据长度
 * @param timeout 超时时间
 * @return true 获取成功
 * @return false 获取失败
 */
bool esp_at_get_http(const char *url, const char **rsp, uint32_t *length, uint32_t timeout)
{
    char cmd[192];

    if (url == NULL)
    {
        return false;
    }

    /* 【改进】URL 缓冲从 128 放大到 192：原来那条带 key 和参数的心知天气 URL
     *        已经接近 120 字符，再加参数就会被截断。 */
    snprintf(cmd, sizeof(cmd), "AT+HTTPCGET=\"%s\"", url);

    /* 【改进】原来这里写死了 10000，函数形参 timeout 完全没用上 */
    if (timeout == 0)
    {
        timeout = 10000;
    }

    return esp_at_send_command(cmd, rsp, length, timeout);
}

/**
 * @brief 初始化sntp时间
 *
 * @return true 初始化成功
 * @return false 初始化失败
 */
bool esp_at_sntp_init(void)
{
    /* 设置sntp服务器 */
    if (!esp_at_send_command("AT+CIPSNTPCFG=1,8,\"cn.ntp.org.cn\",\"ntp.sjtu.edu.cn\"", NULL, NULL, 2000))
    {
        return false;
    }

    /* 从sntp服务器获取时间，此时会校准esp32的rtc时间 */
    if (!esp_at_send_command("AT+CIPSNTPTIME?", NULL, NULL, 2000))
    {
        return false;
    }

    return true;
}

/**
 * @brief 从AT响应中提取 "标记:" 后面的无符号整数
 *
 * @param rsp AT响应
 * @param tag 标记，例如 "+SYSTIMESTAMP:"
 * @param value 输出值
 * @return true 解析成功
 */
static bool esp_at_parse_uint(const char *rsp, const char *tag, uint32_t *value)
{
    const char *p;
    char *end = NULL;
    unsigned long v;

    if (rsp == NULL || tag == NULL || value == NULL)
    {
        return false;
    }

    p = strstr(rsp, tag);
    if (p == NULL)
    {
        return false;
    }
    p += strlen(tag);

    /* 跳过可能存在的空格 */
    while (*p == ' ' || *p == '\t')
    {
        p++;
    }

    /* 【改进】原代码把 strstr 的结果直接加偏移使用，模块回 ERROR 时是野指针；
     *        这里不仅判空，还校验 strtoul 的结束位置，防止把乱码当数字。 */
    v = strtoul(p, &end, 10);
    if (end == p)
    {
        return false;
    }

    *value = (uint32_t)v;
    return true;
}

/**
 * @brief 从esp32获取时间戳
 *
 * @param timestamp 时间戳
 * @return true 获取成功
 * @return false 获取失败
 */
bool esp_at_get_time(uint32_t *timestamp)
{
    const char *rsp = NULL;
    uint32_t value = 0;

    if (timestamp == NULL)
    {
        return false;
    }

    if (!esp_at_send_command("AT+SYSTIMESTAMP?", &rsp, NULL, 2000))
    {
        return false;
    }

    if (!esp_at_parse_uint(rsp, "+SYSTIMESTAMP:", &value))
    {
        return false;
    }

    /* 合理的时间戳下限：2020-09-13。避免把 0 或解析残值写进 RTC，
     * 导致屏幕显示 1970 年。 */
    if (value < 1600000000UL)
    {
        return false;
    }

    *timestamp = value;
    return true;
}

/**
 * @brief 获取wifi的ip地址，ip地址格式为xxx.xxx.xxx.xxx
 *
 * @param ip ip地址
 * @return true 获取成功
 * @return false 获取失败
 */
bool esp_at_wifi_get_ip(char ip[16])
{
    const char *rsp = NULL;
    const char *p;
    uint32_t i = 0;

    if (ip == NULL)
    {
        return false;
    }
    ip[0] = '\0';

    if (!esp_at_send_command("AT+CIPSTA?", &rsp, NULL, 2000))
    {
        return false;
    }

    /* 解析ip地址，响应示例：+CIPSTA:ip:"192.168.1.1" 或 +CIPSTA:ip:192.168.1.1 */
    p = strstr(rsp, "+CIPSTA:ip:");
    if (p == NULL)
    {
        return false;
    }
    p += strlen("+CIPSTA:ip:");

    /* 【改进】原代码 if (pip) 判断写在"加过偏移之后"，永远为真，形同没判空；
     *        这里先判空，并且对拷贝长度做严格边界控制（缓存只有 16 字节）。 */
    if (*p == '"')
    {
        p++;
    }

    while (*p != '\r' && *p != '\n' && *p != '"' && *p != '\0' && i < 15)
    {
        ip[i++] = *p++;
    }
    ip[i] = '\0';

    return (i > 0);
}

/**
 * @brief 获取wifi的mac地址，mac地址格式为xx:xx:xx:xx:xx:xx
 *
 * @param mac mac地址
 * @return true 获取成功
 * @return false 获取失败
 */
bool esp_at_wifi_get_mac(char mac[18])
{
    const char *rsp = NULL;
    const char *p;
    uint32_t i = 0;

    if (mac == NULL)
    {
        return false;
    }
    mac[0] = '\0';

    if (!esp_at_send_command("AT+CIPSTAMAC?", &rsp, NULL, 2000))
    {
        return false;
    }

    /* 解析mac地址，响应示例：+CIPSTAMAC:mac:"00:11:22:33:44:55" */
    p = strstr(rsp, "+CIPSTAMAC:mac:");
    if (p == NULL)
    {
        return false;
    }
    p += strlen("+CIPSTAMAC:mac:");

    if (*p == '"')
    {
        p++;
    }

    while (*p != '\r' && *p != '\n' && *p != '"' && *p != '\0' && i < 17)
    {
        mac[i++] = *p++;
    }
    mac[i] = '\0';

    return (i > 0);
}
