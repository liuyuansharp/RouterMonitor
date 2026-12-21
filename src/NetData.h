#ifndef __NETDATA_H
#define __NETDATA_H

#include <ESP8266WiFi.h>
#include <string>
#include "config.h"

/* ---------------------------------------------------------------------------
 * netdata 取数层（已适配 netdata v2.x 的 /api/v1/data）
 *
 * 目标机器实测版本：192.168.31.160:7777 = v2.13.0-680-nightly
 * 与旧版（netdata 1.x）的实测差异：
 *   1) options=s / options=sum（把所有维度求和成一列）已失效：响应里
 *      dimensions 仍是全维度、options 回显里 s 被丢掉。所以求和只能客户端
 *      自己做 —— 见 NetChartData::latest_sum。
 *   2) 空参数 &dimensions= 在 format=array 下直接 404（旧版会当成“全部维度”）。
 *      现在 filter 为空就整段不拼。
 *   3) coretemp 图表改名，并且拆成“每个传感器一张图”，数值直接就是摄氏度：
 *        旧 sensors.coretemp_isa_0000_temperature                       -> 404
 *        新 sensors.temperature_coretemp-isa-0000_temp1_Package_id_0_input
 *      所以温度不能再除以核心数。
 *   4) mem.available 的维度 available -> avail，单位 KiB -> MiB。
 *      旧的 mem.total 图也没了（改叫 system.ram）。
 *   5) 响应外层字段变多（timings / db_points_per_tier / functions ...），
 *      原来 4096 字节的 DynamicJsonDocument 已经很吃紧。
 *
 * 因此改成直接要 format=csv：一个响应几十字节（system.cpu 全维度也只有
 * ~270 字节），解析用纯字符串，不再需要 JSON 文档，省 ~4 KB 堆。
 * CSV 行是“新→旧”排列，第一行就是最新值。
 * ------------------------------------------------------------------------- */

class NetChartData
{
public:
    bool ok;         // 请求成功且至少解析出一个数值
    int columns;     // 数据列（维度）个数，不含时间列
    int rows;        // 解析到的数据行数

    double latest;     // 最新一行的第一个数值列（单维度图表就是它本身）
    double latest_sum; // 最新一行所有数值列之和（多维度图表用，例如 system.cpu）
    double max;        // 窗口内最大值
    double min;        // 窗口内最小值
    double max_abs;    // 窗口内绝对值最大（网速用：计数器回绕会给出负值）

    // chia：全节点 /api/get_balance 返回的三个数值
    float tot; // 总余额 balance
    float b1;  // *maeq
    float b2;  // *djuq

    NetChartData() { clear(); }

    void clear()
    {
        ok = false;
        columns = 0;
        rows = 0;
        latest = 0;
        latest_sum = 0;
        max = 0;
        min = 0;
        max_abs = 0;
        tot = 0;
        b1 = 0;
        b2 = 0;
    }
};

// CSV 里的一个字段 -> double；"null"（该时刻无数据）和非数字都算失败
static bool netdataParseNumber(const String &text, double &value)
{
    int len = text.length();
    if (len == 0 || len > 24)
        return false;

    char head = text.charAt(0);
    if (head == 'n' || head == 'N') // null / Null / No metrics...
        return false;

    char buf[25];
    for (int i = 0; i < len; i++)
        buf[i] = text.charAt(i);
    buf[len] = 0;

    char *end = 0;
    value = strtod(buf, &end);
    return end != buf;
}

// 解析 CSV 正文：表头 "time,avail" / "time,guest_nice,guest,..."，数据行
// "2026-12-20 14:28:00,457885.5"（时间列含空格，但没有逗号，按逗号切分安全）
static bool netdataParseCsvStream(WiFiClient &client, NetChartData &data)
{
    String header = client.readStringUntil('\n');
    if (header.length() == 0)
        return false;
    header.replace("\r", "");

    int columns = 0;
    int header_len = (int)header.length();
    for (int i = 0; i < header_len; i++)
        if (header.charAt(i) == ',')
            columns++;
    data.columns = columns;
    if (columns < 1)
        return false;

    bool first_row = true;

    while (data.rows < 16)
    {
        if (!client.available() && !client.connected())
            break;

        String line = client.readStringUntil('\n');
        if (line.length() == 0)
        {
            if (!client.available())
                break;
            continue;
        }
        line.replace("\r", "");

        char head = line.charAt(0);
        if (head < '0' || head > '9')
            break; // 例如 "No metrics where matched to query."

        double row_first = 0;
        double row_sum = 0;
        bool row_has_value = false;

        // 跳过时间列（第一个逗号之前）
        int comma = line.indexOf(',');
        int pos = (comma < 0) ? line.length() : comma + 1;

        while (true)
        {
            comma = line.indexOf(',', pos);
            String field = (comma < 0) ? line.substring(pos) : line.substring(pos, comma);

            double value;
            if (netdataParseNumber(field, value))
            {
                if (!row_has_value)
                {
                    row_first = value;
                    data.max = value;
                    data.min = value;
                    data.max_abs = fabs(value);
                    row_has_value = true;
                }
                else
                {
                    if (value > data.max)
                        data.max = value;
                    if (value < data.min)
                        data.min = value;
                    if (fabs(value) > data.max_abs)
                        data.max_abs = fabs(value);
                }
                row_sum += value;
            }

            if (comma < 0)
                break;
            pos = comma + 1;
        }

        if (!row_has_value)
            break;

        if (first_row)
        {
            data.latest = row_first;
            data.latest_sum = row_sum;
            first_row = false;
        }
        data.rows++;
    }

    data.ok = (data.rows > 0);
    return data.ok;
}

bool getNetDataInfoWithDimension(String chartID, NetChartData &data, String dimensions_filter)
{
    const char *NETDATA_HOST = g_conf.netdata_ip.c_str();
    int NETDATA_PORT = g_conf.netdate_port;

    data.clear();

    String reqRes = "/api/v1/data?chart=" + chartID + "&format=csv&points=3&after=-3";

    // 空着的 &dimensions= 会让 netdata v2 直接 404，所以为空就整段不拼
    if (dimensions_filter.length() > 0)
        reqRes = reqRes + "&dimensions=" + dimensions_filter;

    WiFiClient client;
    client.setTimeout(4000);

    if (!client.connect(NETDATA_HOST, NETDATA_PORT))
    {
        Serial.println(" connection failed!");
        client.stop();
        return false;
    }

    String httpRequest = String("GET ") + reqRes + " HTTP/1.1\r\n" +
                         "Host: " + NETDATA_HOST + "\r\n" +
                         "Connection: close\r\n\r\n";
    client.print(httpRequest);

    // 必须是 200：非 200 时正文不是 CSV，老代码会把上一条数据的 max 当成结果继续显示
    String status_response = client.readStringUntil('\n');
    Serial.print("status_response: ");
    Serial.println(status_response);
    if (status_response.indexOf("200") < 0)
    {
        client.stop();
        return false;
    }

    // 跳过响应头
    if (!client.find("\r\n\r\n"))
    {
        client.stop();
        return false;
    }

    bool ret = netdataParseCsvStream(client, data);
    client.stop();
    return ret;
}

bool getNetDataInfo(String chartID, NetChartData &data)
{
    return getNetDataInfoWithDimension(chartID, data, "");
}

void parseNetDataChiaResponse(WiFiClient &client, NetChartData &data)
{
    // Stream& input;

    DynamicJsonDocument doc(2048);

    DeserializationError error = deserializeJson(doc, client);

    if (error)
    {
        Serial.print(F("deserializeJson() failed: "));
        Serial.println(error.f_str());
        return;
    }

    data.tot = doc["balance"];
    data.b1 = doc["*maeq"];
    data.b2 = doc["*djuq"];
}

bool getNetDataChiaInfoFromFullNode(NetChartData &data)
{
    const char *NETDATA_HOST = "192.168.11.76";
    int NETDATA_PORT = 5000;

    String reqRes = "/api/get_balance";

    WiFiClient client;
    bool ret = false;

    // 建立http请求信息
    String httpRequest = String("GET ") + reqRes + " HTTP/0.1\r\n" + "Host: " + NETDATA_HOST + "\r\n" + "Connection: close\r\n\r\n";

    // 尝试连接服务器
    if (client.connect(NETDATA_HOST, NETDATA_PORT))
    {
        // 向服务器发送http请求信息
        client.print(httpRequest);
        Serial.println("Sending request: ");
        Serial.println(httpRequest);

        // 获取并显示服务器响应状态行
        String status_response = client.readStringUntil('\n');
        Serial.print("status_response: ");
        Serial.println(status_response);
        // 使用find跳过HTTP响应头
        if (client.find("\r\n\r\n"))
        {
            Serial.println("Found Header End. Start Parsing.");
        }

        // 利用ArduinoJson库解析NetData返回的信息
        parseNetDataChiaResponse(client, data);
        ret = true;
    }
    else
    {
        Serial.println(" connection failed!");
    }
    // 断开客户端与服务器连接工作
    client.stop();
    return ret;
}

bool getNetDataChiaInfo(NetChartData &data)
{
    return getNetDataChiaInfoFromFullNode(data);
}

#endif

