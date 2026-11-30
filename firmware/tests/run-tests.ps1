param(
    [string]$VcVars = 'D:\c语言\新建文件夹\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
$firmwareRoot = Split-Path -Parent $PSScriptRoot
$taskRoot = Split-Path -Parent $firmwareRoot
$buildDir = Join-Path $firmwareRoot 'build\host-tests'
$tempDir = Join-Path $taskRoot 'tmp'
New-Item -ItemType Directory -Path $buildDir, $tempDir -Force | Out-Null
if (!(Test-Path -LiteralPath $VcVars)) { throw "MSVC environment script missing: $VcVars" }
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
try {
    $env:TEMP = $tempDir
    $env:TMP = $tempDir
    $buildScript = Join-Path $buildDir 'build-tests.cmd'
    $commands = @"
@echo off
chcp 65001 >nul
call "$VcVars" >nul
if errorlevel 1 exit /b 1
cd /d "$buildDir"
cl /nologo /std:c11 /W4 /WX /Od /Zi /I"$firmwareRoot\include" "$PSScriptRoot\test_power.c" "$firmwareRoot\src\power.c" "$firmwareRoot\src\measurement.c" /Fe:test_power.exe /Fd:test_power.pdb /link /INCREMENTAL:NO
if errorlevel 1 exit /b 1
cl /nologo /std:c11 /W4 /WX /Od /Zi /I"$firmwareRoot\include" "$PSScriptRoot\test_main.c" "$firmwareRoot\src\power.c" "$firmwareRoot\src\measurement.c" /Fe:test_main.exe /Fd:test_main.pdb /link /INCREMENTAL:NO
if errorlevel 1 exit /b 1
cl /nologo /std:c11 /W4 /WX /Od /Zi /I"$firmwareRoot\include" "$PSScriptRoot\test_display.c" "$firmwareRoot\src\display.c" "$firmwareRoot\src\power.c" /Fe:test_display.exe /Fd:test_display.pdb /link /INCREMENTAL:NO
exit /b %errorlevel%
"@
    $commands = $commands.Replace("`r`n", "`n").Replace("`n", "`r`n")
    [System.IO.File]::WriteAllText($buildScript, $commands, [System.Text.UTF8Encoding]::new($false))
    & $env:ComSpec /d /c $buildScript
    if ($LASTEXITCODE -ne 0) { throw "Host test compilation failed ($LASTEXITCODE)." }
    $exe = Join-Path $buildDir 'test_power.exe'
    & $exe | Tee-Object -FilePath (Join-Path $buildDir 'results.txt')
    if ($LASTEXITCODE -ne 0) { throw "Host tests failed ($LASTEXITCODE)." }
    $mainExe = Join-Path $buildDir 'test_main.exe'
    foreach ($index in 0..4) {
        & $mainExe 'route' $index | Tee-Object -FilePath (Join-Path $buildDir 'results.txt') -Append
        if ($LASTEXITCODE -ne 0) { throw "Main routing scenario $index failed ($LASTEXITCODE)." }
    }
    & $mainExe 'fault-display' 3 | Tee-Object -FilePath (Join-Path $buildDir 'results.txt') -Append
    if ($LASTEXITCODE -ne 0) { throw "Main display interlock regression failed ($LASTEXITCODE)." }
    & (Join-Path $buildDir 'test_display.exe') $buildDir | Tee-Object -FilePath (Join-Path $buildDir 'results.txt') -Append
    if ($LASTEXITCODE -ne 0) { throw "Display tests failed ($LASTEXITCODE)." }
} finally {
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
