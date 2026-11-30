# 第三方来源与修改

`Drivers/STM32F0xx_HAL_Driver` 与 `Drivers/CMSIS` 复用官方课程 V2 工程所带 STM32Cube FW_F0 V1.11.5 组件，原样保留其版权头和各级 LICENSE.txt。课程仓库：<https://gitee.com/chen11232/multi-output-ammeter>，读取提交 `0ef19fac30cd457f17d6eac628519d803c2ef392`。

- HAL：组件 LICENSE.txt 规定无附带包许可证时适用 BSD-3-Clause。
- CMSIS 内核：Apache-2.0，完整正文在 `Drivers/CMSIS/LICENSE.txt`。
- ST CMSIS 设备：组件 LICENSE.txt 规定无附带包许可证时适用 Apache-2.0。
- `Drivers/CMSIS/Device/ST/STM32F0xx/Source/Templates/system_stm32f0xx.c` 和 GNU 启动模板 `Drivers/CMSIS/Device/ST/STM32F0xx/Source/Templates/gcc/startup_stm32f070x6.s` 来自同一 V2 工程 `Core` 下 ST 模板。GNU 启动汇编的行为修改：Default_Handler 转到 Error_Handler，先关闭输出再由看门狗复位。
- `MDK-ARM/startup_stm32f070x6.s` 来自该 V2 工程的 ARMASM 启动模板，保留版权和许可头；本任务将栈改为1536字节、heap改为0，Default_Handler 同样先进入 Error_Handler。
- `MDK-ARM/Flash/STM32F0xx_32.FLM` 为官方 Keil STM32F0xx_DFP 2.1.1 中的未修改算法。使用其自身 ARM 宽松许可，完整许可及来源见 `MDK-ARM/Flash/README.md`，不是套用 CMSIS 内核的 Apache 许可。

控制、测量、显示和板级适配等应用代码位于 `src` 与 `include`。HAL、CMSIS 和下载算法的许可证随相应组件提供。
