param(
    [string]$KeilRoot = 'D:/51/Keil5'
)
$ErrorActionPreference = 'Stop'
$uv4 = Join-Path $KeilRoot 'UV4/UV4.exe'
$fromelf = Join-Path $KeilRoot 'ARM/ARMCC/bin/fromelf.exe'
if (!(Test-Path -LiteralPath $uv4)) { throw "Keil uVision missing: $uv4" }
if (!(Test-Path -LiteralPath $fromelf)) { throw "ARM Compiler 5 fromelf missing: $fromelf" }
$project = Join-Path $PSScriptRoot 'PowerMeter.uvprojx'
$log = Join-Path $PSScriptRoot 'build.log'
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
try {
    $temp = Join-Path $PSScriptRoot '../../tmp'
    New-Item -ItemType Directory -Force -Path $temp,(Join-Path $PSScriptRoot 'Objects'),(Join-Path $PSScriptRoot 'Listings') | Out-Null
    $env:TEMP = (Resolve-Path -LiteralPath $temp).Path
    $env:TMP = $env:TEMP
    # Run uVision's real rebuild in a hidden process; no download/debug command.
    if (Test-Path -LiteralPath $log) { Remove-Item -LiteralPath $log }
    $arguments = @('-r', ('"' + $project + '"'), '-t', 'PowerMeter_V2', '-o', ('"' + $log + '"'))
    $process = Start-Process -FilePath $uv4 -ArgumentList $arguments -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddMinutes(2)
    while (!$process.WaitForExit(1000)) {
        if ([DateTime]::UtcNow -gt $deadline) {
            $process.Kill()
            throw 'Keil build exceeded 2 minutes; inspect build.log.'
        }
    }
    if (!(Test-Path -LiteralPath $log)) { throw 'Keil did not produce a build log.' }
    $content = Get-Content -LiteralPath $log -Raw
    Write-Output $content
    if ($process.ExitCode -ne 0 -or $content -notmatch '0 Error\(s\), 0 Warning\(s\)') {
        throw "Keil rebuild failed or warned (exit $($process.ExitCode)): $log"
    }
    Push-Location $PSScriptRoot
    try {
        & $fromelf '--bin' '--output=Objects/power-meter.bin' 'Objects/power-meter.axf'
        if ($LASTEXITCODE -ne 0) { throw 'Keil BIN export failed' }
    } finally { Pop-Location }
    Write-Output 'Built Objects/power-meter.axf, .hex and .bin'
} finally {
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
