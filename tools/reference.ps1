# A manual, one-launch-per-boot check for a dedicated Windows 11 x64 test PC.
# This script never restarts Windows, schedules work or changes system settings.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Stage','Trial','Measure','Summary')]
    [string]$Action
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$cases = @('empty') + @(1..10 | ForEach-Object { 'o{0:D2}' -f $_ })
$culture = [Globalization.CultureInfo]::InvariantCulture
$csvOptions = @{Encoding='UTF8'}
if ($PSVersionTable.PSVersion.Major -lt 6) { $csvOptions.NoTypeInformation = $true }

function New-ReferenceKit {
    & .\build.ps1 bench
    $version = (Get-Item -LiteralPath 'dist/PDFViewer.exe').VersionInfo.ProductVersion
    $archive = "PDFViewer-$version-win-x64.zip"
    $hash = (Get-FileHash -LiteralPath $archive).Hash
    if ((Get-Content -LiteralPath SHA256SUMS.txt) -notcontains "$hash  $archive") {
        throw 'Package the current build first.'
    }
    $corpus = Get-Content -LiteralPath 'docs/results/corpus.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    $samples = @($corpus | Where-Object { $_.group -eq 'ordinary' })
    if ($samples.Count -ne 10) { throw 'The ordinary corpus should contain 10 files.' }
    foreach ($sample in $samples) {
        if ($sample.name -ne [IO.Path]::GetFileName($sample.name) -or
            (Get-FileHash -LiteralPath (Join-Path '.build/fixtures' $sample.name)).Hash -ne $sample.sha256) {
            throw 'Generate the recorded test corpus before staging.'
        }
    }
    # Create a new folder. Never overwrite a previous kit or measurement.
    $kit = (New-Item -ItemType Directory -Path '.build/reference').FullName
    foreach ($item in 'dist','tools','.build/fixtures','results') {
        New-Item -ItemType Directory -Path (Join-Path $kit $item) | Out-Null
    }
    & "$env:SystemRoot\System32\tar.exe" -xf $archive -C (Join-Path $kit 'dist')
    if ($LASTEXITCODE) { throw 'Portable extraction failed.' }
    foreach ($name in 'PDFViewer.exe','pdfium.dll') {
        $path = Join-Path 'dist' $name
        if ((Get-FileHash -LiteralPath (Join-Path $kit $path)).Hash -ne (Get-FileHash -LiteralPath $path).Hash) {
            throw 'The runtime in the archive differs from the build. Package the current build again.'
        }
    }
    Copy-Item -LiteralPath '.build/bench.exe' -Destination (Join-Path $kit '.build')
    Copy-Item -LiteralPath 'tools/reference.ps1' -Destination (Join-Path $kit 'tools')
    foreach ($sample in $samples) {
        $file = Join-Path '.build/fixtures' $sample.name
        Copy-Item -LiteralPath $file -Destination (Join-Path $kit $file)
    }
    $inputs = Get-ChildItem -LiteralPath $kit -File -Recurse | ForEach-Object {
        [pscustomobject]@{path=$_.FullName.Substring($kit.Length+1); sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}
    }
    $inputs | Export-Csv -LiteralPath (Join-Path $kit 'inputs.csv') @csvOptions
    Write-Host "Ready in $kit. Copy the whole folder to the test PC. Use Trial before the first restart."
}

function Confirm-ReferenceFiles {
    $inputs = @(Import-Csv -LiteralPath 'inputs.csv' -Encoding UTF8)
    if ($inputs.Count -lt 14) { throw 'Incomplete test kit.' }
    foreach ($entry in $inputs) {
        if ([IO.Path]::IsPathRooted($entry.path) -or $entry.path.Contains('..') -or
            (Get-FileHash -LiteralPath $entry.path).Hash -ne $entry.sha256) {
            throw "Test kit changed at $($entry.path)."
        }
    }
}

function Write-ReferenceSummary($rows) {
    $fail = @()
    foreach ($key in $cases) {
        $times = @($rows | Where-Object { $_.sample -eq $key } |
            ForEach-Object { [double]::Parse($_.milliseconds,$culture) } | Sort-Object)
        if ($times.Count -ne 20) {
            Write-Host "$key has $($times.Count) of 20 measurements"
            continue
        }
        $target = if ($key -eq 'empty') { 1000 } else { 2000 }
        Write-Host ('{0,-5}  median {1,8:F2} ms  p95 {2,8:F2} ms  limit {3} ms' -f $key,$times[9],$times[18],$target)
        if ($times[18] -gt $target) { $fail += $key }
    }
    if ($fail.Count) { throw "Exceeded the p95 limit for $fail." }
    if ($rows.Count -ne 220) { throw "Incomplete series with $($rows.Count) of 220 samples." }
    Write-Host 'PASS startup timing limits. Check the reboot and environment record before accepting the run.'
}

Push-Location -LiteralPath $root
try {
    if ($Action -eq 'Stage') {
        New-ReferenceKit
        return
    }
    if (!(Test-Path -LiteralPath 'inputs.csv') -or !(Test-Path -LiteralPath 'results')) {
        throw 'Run this action from the staged reference kit.'
    }
    $rows = @(Get-ChildItem -LiteralPath 'results' -Filter 'sample-*.csv' -File | Sort-Object Name |
              ForEach-Object { Import-Csv -LiteralPath $_.FullName -Encoding UTF8 })
    # Accept a single ordered series from one unchanged kit and system.
    $fingerprint = (Get-FileHash -LiteralPath 'inputs.csv').Hash
    for ($n = 0; $n -lt $rows.Count; ++$n) {
        $row = $rows[$n]
        $ms = [double]::Parse($row.milliseconds,$culture)
        if ($n -ge 220 -or [int]$row.number -ne ($n+1) -or $row.sample -ne $cases[$n%11] -or
            $row.kit -ne $fingerprint -or $row.system -ne $rows[0].system -or
            [double]::IsNaN($ms) -or [double]::IsInfinity($ms) -or $ms -le 0 -or
            ($n -gt 0 -and [long]$row.bootUtcTicks -le [long]$rows[$n-1].endUtcTicks)) {
            throw "Invalid, repeated or inconsistent reference sample $($n+1)."
        }
    }
    if ($Action -eq 'Summary') {
        Confirm-ReferenceFiles
        Write-ReferenceSummary $rows
        return
    }
    if ($rows.Count -ge 220) { throw 'All measurements are present. Run Summary.' }
    $os = Get-CimInstance -ClassName Win32_OperatingSystem
    $cpu = Get-CimInstance -ClassName Win32_Processor | Select-Object -First 1
    $system = "$($os.Caption) $($os.Version) $($os.OSArchitecture) / $($cpu.Name) / $($cpu.NumberOfCores) cores / $($os.TotalVisibleMemorySize) KiB"
    if ($rows.Count -and $system -ne $rows[0].system) { throw 'The test environment changed.' }
    $boot = $os.LastBootUpTime.ToUniversalTime().Ticks
    $key = if ($Action -eq 'Trial') { 'o02' } else { $cases[$rows.Count%11] }
    # One caller at a time, including failures. Record attempts before invoking
    # the harness. Leave incomplete attempts visible for the test operator.
    $lock = [IO.File]::Open((Join-Path $root 'results/launch.lock'),'CreateNew','Write','None')
    try {
        $last = Get-ChildItem -LiteralPath 'results' -Filter '*.attempt' -File | Sort-Object Name -Descending | Select-Object -First 1
        if (($last -and $boot -le [long]$last.BaseName) -or
            ($rows.Count -and $boot -le [long]$rows[-1].endUtcTicks)) {
            throw 'A launch has already been attempted on this boot. Restart the test PC before the next launch.'
        }
        $begin = [DateTime]::UtcNow
        $marker = Join-Path 'results' "$($begin.Ticks).attempt"
        "$Action $key $boot" | Set-Content -LiteralPath $marker -Encoding ASCII -NoNewline
        & .\.build\bench.exe single .\dist\PDFViewer.exe $key
        if ($LASTEXITCODE) { throw 'Viewer launch failed.' }
        $end = [DateTime]::UtcNow
        # Read the viewer and PDF contents only after the measurement.
        Confirm-ReferenceFiles
        $raw = @(Import-Csv -LiteralPath '.build/bench-single/startup.csv')
        if ($raw.Count -ne 1 -or $raw[0].sample -ne $key -or $raw[0].run -ne '1') {
            throw 'Unexpected single-launch output.'
        }
        if ($Action -eq 'Trial') {
            Write-Host 'PASS one trial launch and post-launch hashes. Excluded from cold results.'
            return
        }
        $number = $rows.Count+1
        $file = 'results/sample-{0:D3}.csv' -f $number
        [pscustomobject]@{
            number=$number; sample=$key; milliseconds=$raw[0].milliseconds
            bootUtcTicks=$boot; dispatchUtcTicks=$begin.Ticks; endUtcTicks=$end.Ticks
            uptimeSeconds=([TimeSpan]::FromTicks($begin.Ticks-$boot)).TotalSeconds.ToString('F2',$culture)
            system=$system; kit=$fingerprint
        } | Export-Csv -LiteralPath $file -NoClobber @csvOptions
        Write-Host "Recorded sample $number of 220. Review the conditions for this boot."
    } finally {
        $lock.Dispose()
        Remove-Item -LiteralPath 'results/launch.lock'
    }
} finally {
    Pop-Location
}
