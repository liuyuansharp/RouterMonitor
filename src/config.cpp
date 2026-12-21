#include "config.h"

//监控网口,netdata温度标识,核心数量,目标IP,目标端口,目标内存(G),第二节点netdata温度标识（双路节点才需要）
//
//netdata v2.x 适配（实测 v2.13.0-680-nightly @192.168.31.160:7777）：
//  * coretemp 图表已改名并拆成“每个传感器一张图”，直接读包温：
//      旧 sensors.coretemp_isa_0000_temperature -> 404
//      新 sensors.temperature_coretemp-isa-0000_temp1_Package_id_0_input（单位就是 °C）
//  * mem.available 现在是 MiB（旧版 KiB），所以 tot_memory 必须填真实 GB：
//      system.ram 实测 free+used+cached+buffers ≈ 644580 MiB ≈ 630 GB
//  * core 现在只用于 system.cpu 的“各维度求和后除以核数”（v2 不再支持 options=s）
// Cf g_conf = {"net.br0","sensors.pch_lewisburg_virtual_0_temperature",1,"192.168.31.160",7777,384};
Cf g_conf = {"net.br0","sensors.temperature_coretemp-isa-0000_temp1_Package_id_0_input",27,"192.168.31.160",7777,630,"sensors.temperature_coretemp-isa-0001_temp1_Package_id_1_input"};
//轮询IP1
// Cf g_conf1 = {"net.br0","sensors.pch_lewisburg_virtual_0_temperature",1,"192.168.31.160",7777,384};
Cf g_conf1 = {"net.br0","sensors.temperature_coretemp-isa-0000_temp1_Package_id_0_input",27,"192.168.31.160",7777,630,"sensors.temperature_coretemp-isa-0001_temp1_Package_id_1_input"};


//轮询IP2
// Cf g_conf2 = {"net.enp1s0","sensors.acpitz_acpi_0_temperature",1,"192.168.31.52",7777,8};
// 192.168.31.66 本次探测时不在线（7777 无响应），图表名按 v2 命名规则同步；上线后需实测确认
Cf g_conf2 = {"net.wlp1s0","sensors.temperature_coretemp-isa-0000_temp1_Package_id_0_input",7,"192.168.31.66",7777,8};
