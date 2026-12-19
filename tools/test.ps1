[CmdletBinding()]
param(
    [string]$Python = 'python.exe',
    [switch]$WithPrint,
    [switch]$Benchmark,
    [switch]$FreshFiles,
    [switch]$InspectPrinters,
    [switch]$Endurance,
    [switch]$Explorer,
    [switch]$ReuseFixtures
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
function Invoke-ViewerCheck([string]$name, [string]$program, [string[]]$options) {
    Write-Host "Running $name"
    & $program @options 2>&1 | Tee-Object -FilePath ".build/final/$name.log"
    if ($LASTEXITCODE) { throw "$name failed with exit code $LASTEXITCODE" }
}
try {
    New-Item -ItemType Directory -Force '.build/final' | Out-Null
    $targets = @('ui','tests','probe','bench')
    foreach ($target in $targets) {
        & .\build.ps1 $target
    }
    if (!$ReuseFixtures) {
        Invoke-ViewerCheck 'generate' $Python @('-X','utf8','tests/fixtures.py')
    }
    if (!(Test-Path -LiteralPath '.build/fixtures/s02-scan.pdf')) {
        throw 'A full generated corpus is required. Run this script without -ReuseFixtures.'
    }

    if ($WithPrint) {
        Get-Command 'pdftoppm.exe' -ErrorAction Stop | Out-Null
        # All generated output uses explicit workspace paths and the Windows
        # PDF driver. The physical default printer is never used for output.
        Invoke-ViewerCheck 'probe' '.\.build\probe.exe' @('.build\print-probe.pdf')
        Invoke-ViewerCheck 'native' '.\.build\tests.exe' @('print')
    } else {
        Invoke-ViewerCheck 'probe' '.\.build\probe.exe' @()
        Invoke-ViewerCheck 'native' '.\.build\tests.exe' @()
    }
    foreach ($mode in 'theme','keys','clipboard','editor') {
        Invoke-ViewerCheck $mode '.\.build\ui.exe' @($mode)
    }
    Invoke-ViewerCheck 'access' '.\.build\bench.exe' @('access')
    Invoke-ViewerCheck 'shell' '.\.build\bench.exe' @('shell')
    if ($Explorer) {
        Invoke-ViewerCheck 'explorer' '.\.build\bench.exe' @('explorer')
    }
    if ($InspectPrinters) {
        Invoke-ViewerCheck 'drivers' '.\.build\tests.exe' @('drivers')
    }
    if ($WithPrint) {
        foreach ($mode in 'picker','full','reuse','feedback') {
            Invoke-ViewerCheck $mode '.\.build\ui.exe' @($mode)
        }
        Invoke-ViewerCheck 'visual' $Python @('-X','utf8','tests/verify.py')
    } else {
        Invoke-ViewerCheck 'ui' '.\.build\ui.exe' @()
        Invoke-ViewerCheck 'reuse' '.\.build\ui.exe' @('reuse')
    }
    if ($Endurance) {
        Invoke-ViewerCheck 'endurance' '.\.build\ui.exe' @('endurance')
    }
    if ($FreshFiles) {
        Invoke-ViewerCheck 'fresh' '.\.build\bench.exe' @('fresh')
    }
    if ($Benchmark) {
        Invoke-ViewerCheck 'benchmark' '.\.build\bench.exe' @('full')
        Invoke-ViewerCheck 'navigation' '.\.build\bench.exe' @('navigation')
        $metrics = @('-X','utf8','tests/metrics.py','--navigation','.build/bench-navigation/navigation.csv')
        if ($WithPrint) { $metrics += @('--feedback','.build/feedback.csv') }
        if ($FreshFiles) { $metrics += @('--fresh','.build/bench-fresh/startup.csv') }
        Invoke-ViewerCheck 'metrics' $Python $metrics
    }
    Write-Host 'Checks finished. Inspect .build/final for logs and .build/bench for benchmark data.'
} finally {
    Pop-Location
}
