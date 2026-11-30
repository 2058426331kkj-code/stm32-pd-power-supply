# USB-C PD 数控直流电源

基于 STM32F070F6P6 和 CH224K 的桌面直流电源。用三颗按键选择输出档位、设置过流关断阈值，OLED 显示实测电压、电流和输出状态。仓库包含可用 Keil 编译的固件，以及 Altium 原理图和 PCB 工程。

| OLED 档位 | 输出来源 |
| --- | --- |
| 1.8 V、3.3 V | 板上对应的稳压电源 |
| VBUS 5V、9 V、12 V | CH224K 请求对应的 USB-C PD 档位，再将充电器的 VBUS 接到输出端 |

`VBUS 5V` 表示标称 5 V 的直通档。实际电压跟随充电器，例如空载时输入 5.2 V，输出也会接近 5.2 V。9 V 和 12 V 档需要充电器支持对应的 PD 档位。

## 按键操作

上电默认选中 `VBUS 5V`，过流关断阈值为 500 mA，输出关闭。先松开全部按键，再开始操作。

- **SW1** 在输出关闭时循环选择 `POWER`、`SET` 和 `TRIP`。
- **SW2 / SW3** 在 `SET` 和 `TRIP` 中切换档位或增减阈值，在 `POWER` 中开启输出。输出开启或等待期间，按 **SW2** 或 **SW3** 关闭输出。
- 发生可复位故障后，排除原因，再按 **SW1** 确认。确认后输出保持关闭。

`SET` 显示所选档位，`OUT` 和 `LOAD` 显示采样结果。`TRIP` 是过流关断阈值。固件还会在过压、欠压或采样异常时关闭输出。

## Keil 编译

1. 克隆仓库或下载 ZIP，保留目录结构。
2. 用 **Keil MDK 5** 打开 [PowerMeter.uvprojx](firmware/MDK-ARM/PowerMeter.uvprojx)，编译器选择 **ARM Compiler 5**。
3. 选择 **PowerMeter_V2**，按 **F7** 编译。HEX 生成在 `firmware/MDK-ARM/Objects/power-meter.hex`。
4. 烧录使用 ST-Link 的 SWD 接口。板上 H2 的 1、2、3 脚分别为 GND、SWCLK、SWDIO，板子另行供电并按探针要求接目标电压参考。工程附带 STM32F0 32 KB 下载算法。

固件使用 Keil MDK 5.24a 和 ARM Compiler 5.06u5 构建。软件回归覆盖五档输出控制、保护和 OLED 显示。实板已有 1.8 V、3.3 V 与 VBUS 5V 档的测量反馈，带载精度和保护响应待实测。

## 硬件文件与来源

Altium 压缩包包含 `Board1.PrjPcb`、`P1.schdoc` 和 `PCB1.pcbdoc`，解压后打开 `Board1.PrjPcb`。 [下载 Altium 工程](hardware/Altium_数控直流电源_2026-11-30.zip)

项目参考嘉立创的多路输出电压电流表课程。 [嘉立创课程](https://wiki.lceda.cn/zh-hans/course-projects/microcontroller/mult-output-ammeter/introduce.html) · [课程源码](https://gitee.com/chen11232/multi-output-ammeter)

HAL、CMSIS、启动文件和下载算法保留上游声明。 [第三方组件说明](firmware/THIRD_PARTY_NOTICES.md)
