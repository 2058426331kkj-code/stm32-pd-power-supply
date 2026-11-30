# STM32F0 Flash 下载算法来源

`STM32F0xx_32.FLM` 为官方 Keil STM32F0xx_DFP 2.1.1 包内 `CMSIS/Flash/STM32F0xx_32.FLM` 的未修改副本。官方来源：<https://www.keil.com/pack/Keil.STM32F0xx_DFP.2.1.1.pack>。

该包 PDSC 将 STM32F070F6 / STM32F070F6Px 对应到此算法，Flash 起始地址 `0x08000000`、大小 `0x8000`（32 KB）；芯片 RAM 为 `0x20000000`、大小 `0x1800`（6 KB）。没有配置 Option Bytes 算法，也没有进行实物下载。

本项目所含 FLM 文件的 SHA-256 为 `61FF6D8413454F86D87056FB0DD6B4E4156CF7ABA49143B99384A4F7FB52423B`。

算法源码的许可原文如下，来自同包 `CMSIS/Flash/STM32F0xx/FlashPrg.c` 和 `FlashDev.c`；不是用 CMSIS 内核的 Apache 许可代替算法自身许可：

```text
Copyright (c) 2014 - 2019 ARM Ltd.

This software is provided 'as-is', without any express or implied warranty.
In no event will the authors be held liable for any damages arising from
the use of this software. Permission is granted to anyone to use this
software for any purpose, including commercial applications, and to alter
it and redistribute it freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software in
   a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

3. This notice may not be removed or altered from any source distribution.
```
