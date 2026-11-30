param([string]$VcVars = 'D:\c语言\新建文件夹\VC\Auxiliary\Build\vcvars64.bat')
$ErrorActionPreference = 'Stop'
$firmwareRoot = Split-Path -Parent $PSScriptRoot
$taskRoot = Split-Path -Parent $firmwareRoot
$buildDir = Join-Path $firmwareRoot 'build\host-i2c-tests'
$tempDir = Join-Path $taskRoot 'tmp'
New-Item -ItemType Directory -Path $buildDir,$tempDir -Force | Out-Null
$source = Get-Content -LiteralPath (Join-Path $firmwareRoot 'src\board.c') -Raw -Encoding UTF8
$matches = [regex]::Matches($source,'(?s)bool board_i2c_write\([^\r\n]+\)\r?\n\{.*?\r?\n\}')
if ($matches.Count -ne 1) { throw 'Cannot unambiguously extract production board_i2c_write.' }
Set-Content -LiteralPath (Join-Path $buildDir 'test_i2c_production.inc') -Value $matches[0].Value -Encoding UTF8
$deviceHeader = Join-Path $firmwareRoot 'Drivers\CMSIS\Device\ST\STM32F0xx\Include\stm32f070x6.h'
$bits = Get-Content -LiteralPath $deviceHeader | Where-Object {
    $_ -match '^#define I2C_(CR1_PE|CR2_(START|AUTOEND|NBYTES)|ISR_(BUSY|NACKF|BERR|ARLO|OVR|STOPF|TXIS)|ICR_(STOPCF|NACKCF|BERRCF|ARLOCF|OVRCF))(_Pos|_Msk)?\s'
}
Set-Content -LiteralPath (Join-Path $buildDir 'test_i2c_bits.h') -Value $bits -Encoding UTF8
$oldTemp=$env:TEMP
$oldTmp=$env:TMP
try {
    $env:TEMP=$tempDir
    $env:TMP=$tempDir
    $commands=@"
@echo off
chcp 65001 >nul
call "$VcVars" >nul
if errorlevel 1 exit /b 1
cd /d "$buildDir"
cl /nologo /std:c11 /W4 /WX /Od /Zi /I"$buildDir" "$PSScriptRoot\test_i2c.c" /Fe:test_i2c.exe /Fd:test_i2c.pdb /link /INCREMENTAL:NO
exit /b %errorlevel%
"@
    $commands=$commands.Replace("`r`n","`n").Replace("`n","`r`n")
    $batch=Join-Path $buildDir 'build-i2c-tests.cmd'
    [System.IO.File]::WriteAllText($batch,$commands,[System.Text.UTF8Encoding]::new($false))
    & $env:ComSpec /d /c $batch
    if ($LASTEXITCODE -ne 0) { throw "I2C model compilation failed ($LASTEXITCODE)." }
    & (Join-Path $buildDir 'test_i2c.exe') | Tee-Object -FilePath (Join-Path $buildDir 'results.txt')
    if ($LASTEXITCODE -ne 0) { throw "I2C model tests failed ($LASTEXITCODE)." }
} finally { $env:TEMP=$oldTemp; $env:TMP=$oldTmp }
