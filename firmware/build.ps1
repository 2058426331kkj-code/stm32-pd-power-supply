param([string]$ToolchainBin = (Join-Path $PSScriptRoot '../tools/bin'))
$ErrorActionPreference = 'Stop'
$ToolchainBin = (Resolve-Path -LiteralPath $ToolchainBin).Path
# GNU ld on Windows cannot reliably search libraries through non-ASCII paths.
# A junction keeps the existing toolchain in place without copying/installing it.
if ($ToolchainBin -match '[^\x00-\x7F]') {
    $toolchainRoot = Split-Path -Parent $ToolchainBin
    $asciiRoot = 'F:/ai/Codex/tools/arm-gnu-power-meter'
    if (Test-Path -LiteralPath $asciiRoot) {
        $link = Get-Item -LiteralPath $asciiRoot
        if ($link.LinkType -ne 'Junction' -or
            (Resolve-Path -LiteralPath @($link.Target)[0]).Path -ne $toolchainRoot) {
            throw "Toolchain junction has a different target: $asciiRoot"
        }
    } else {
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $asciiRoot) | Out-Null
        New-Item -ItemType Junction -Path $asciiRoot -Target $toolchainRoot | Out-Null
    }
    $ToolchainBin = Join-Path $asciiRoot 'bin'
}
$compiler = Join-Path $ToolchainBin 'arm-none-eabi-gcc.exe'
if (-not (Test-Path -LiteralPath $compiler)) { throw "Compiler not found: $compiler" }
$compiler = (Resolve-Path -LiteralPath $compiler).Path
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path '../tmp' | Out-Null
    $env:TEMP = (Resolve-Path '../tmp').Path
    $env:TMP = $env:TEMP
    New-Item -ItemType Directory -Force -Path 'build/obj' | Out-Null
    $flags = @('-mcpu=cortex-m0','-mthumb','-std=c11','-Os','-g3','-ffunction-sections',
        '-fdata-sections','-fstack-usage','-Wall','-Wextra','-Werror','-DSTM32F070x6',
        '-DUSE_HAL_DRIVER','-Iinclude','-IDrivers/STM32F0xx_HAL_Driver/Inc',
        '-IDrivers/CMSIS/Include','-IDrivers/CMSIS/Device/ST/STM32F0xx/Include')
    $sources = @(Get-ChildItem -LiteralPath 'src' -Filter '*.c' | Sort-Object Name | ForEach-Object { 'src/' + $_.Name })
    $hal = 'hal','hal_adc','hal_adc_ex','hal_cortex','hal_dma','hal_flash','hal_flash_ex',
           'hal_gpio','hal_i2c','hal_i2c_ex','hal_rcc','hal_rcc_ex'
    $sources += @($hal | ForEach-Object { "Drivers/STM32F0xx_HAL_Driver/Src/stm32f0xx_$_.c" })
    $sources += 'Drivers/CMSIS/Device/ST/STM32F0xx/Source/Templates/system_stm32f0xx.c'
    $sources += 'Drivers/CMSIS/Device/ST/STM32F0xx/Source/Templates/gcc/startup_stm32f070x6.s'
    $objects = @()
    foreach ($source in $sources) {
        $object = 'build/obj/' + [IO.Path]::GetFileNameWithoutExtension($source) + '.o'
        & $compiler @flags '-c' $source '-o' $object
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
        $objects += $object
    }
    & $compiler '-mcpu=cortex-m0' '-mthumb' '-nostartfiles' '--specs=nano.specs' '--specs=nosys.specs' @objects '-TSTM32F070F6.ld' '-Wl,--gc-sections,-Map=build/power-meter.map,--print-memory-usage' '-o' 'build/power-meter.elf'
    if ($LASTEXITCODE -ne 0) { throw 'Link failed' }
    foreach ($format in @(@('ihex','hex'),@('binary','bin'))) {
        & (Join-Path $ToolchainBin 'arm-none-eabi-objcopy.exe') '-O' $format[0] 'build/power-meter.elf' ('build/power-meter.' + $format[1])
        if ($LASTEXITCODE -ne 0) { throw 'objcopy failed' }
    }
    & (Join-Path $ToolchainBin 'arm-none-eabi-size.exe') 'build/power-meter.elf'
    if ($LASTEXITCODE -ne 0) { throw 'size failed' }
    Write-Output 'Built build/power-meter.elf, .hex and .bin'
} finally {
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
    Pop-Location
}
