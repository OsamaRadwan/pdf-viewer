# Run with .\build.ps1 package. Archives use a fixed timestamp and sorted entries.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root

function Write-ViewerArchive([string]$base, [string[]]$paths, [string]$output) {
    $directory = (Resolve-Path -LiteralPath $base).Path
    $entries = [string[]]($paths | ForEach-Object { $_.Replace('\','/') })
    [Array]::Sort($entries,[StringComparer]::Ordinal)
    $stamp = [DateTimeOffset]::new(2026,12,19,0,0,0,[TimeSpan]::Zero)
    $tmp = "$output.$([Guid]::NewGuid().ToString('N')).tmp"
    $stream = [IO.File]::Open($tmp,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try {
        try {
            $zip = [IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create,$true)
            try {
                foreach ($name in $entries) {
                    if ([IO.Path]::IsPathRooted($name) -or $name.Contains('..')) { throw "Invalid relative path $name" }
                    $from = [IO.File]::OpenRead((Join-Path $directory $name))
                    try {
                        $entry = $zip.CreateEntry($name,[IO.Compression.CompressionLevel]::Optimal)
                        $entry.LastWriteTime = $stamp
                        $to = $entry.Open()
                        try { $from.CopyTo($to) } finally { $to.Dispose() }
                    } finally { $from.Dispose() }
                }
            } finally { $zip.Dispose() }
        } finally { $stream.Dispose() }
        Move-Item -LiteralPath $tmp -Destination $output -Force
    } finally {
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
    }
}

try {
    Add-Type -AssemblyName System.IO.Compression
    $versionLine = Select-String -LiteralPath 'src/ids.h' -Pattern '^#define APP_VERSION "([0-9.a-z-]+)"$'
    $version = $versionLine.Matches[0].Groups[1].Value
    if (!$version -or (Get-Item -LiteralPath 'dist/PDFViewer.exe').VersionInfo.ProductVersion -ne $version) {
        throw 'Executable version does not match the source.'
    }
    $prefix = "PDFViewer-$version"
    $portable = Join-Path $root "$prefix-win-x64.zip"
    $source = Join-Path $root "$prefix-source.zip"

    $copies = [ordered]@{
        'GUIDE.txt' = 'GUIDE.txt'
        'Notices/README.txt' = 'notices/README.txt'
        'Notices/COPYING.MinGW-w64-runtime.txt' = '.build/w64devkit/COPYING.MinGW-w64-runtime.txt'
        'Notices/GCC-COPYING.RUNTIME.txt' = 'notices/GCC-COPYING.RUNTIME.txt'
        'Notices/GCC-COPYING3.txt' = 'notices/GCC-COPYING3.txt'
        'Notices/PDFium/LICENSE' = '.build/pdfium/LICENSE'
        'Notices/PDFium/args.gn' = '.build/pdfium/args.gn'
        'Notices/PDFium/VERSION' = '.build/pdfium/VERSION'
    }
    $licenses = Get-ChildItem -LiteralPath '.build/pdfium/licenses' -File
    if ($licenses.Count -ne 18 -or !($licenses.Name -contains 'pdfium.txt')) { throw 'Check the PDFium notices.' }
    foreach ($license in $licenses) {
        $copies["Notices/PDFium/licenses/$($license.Name)"] = $license.FullName
    }
    New-Item -ItemType Directory -Force 'dist/Notices/PDFium/licenses' | Out-Null
    foreach ($path in $copies.Keys) {
        $target = Join-Path 'dist' $path
        Copy-Item -LiteralPath $copies[$path] -Destination $target -Force
        if ((Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $copies[$path]).Hash) {
            throw "Notice or guide mismatch for $path"
        }
    }
    $runtime = @('PDFViewer.exe','pdfium.dll') + @($copies.Keys)
    $installed = ($runtime | ForEach-Object { (Get-Item -LiteralPath (Join-Path 'dist' $_)).Length } |
                  Measure-Object -Sum).Sum
    if ($installed -gt 50MB) { throw 'The portable directory exceeds 50 MiB.' }
    Write-ViewerArchive 'dist' $runtime $portable
    if ((Get-Item -LiteralPath $portable).Length -gt 25MB) { throw 'The portable ZIP exceeds 25 MiB.' }

    # Include only project files. Local PDFs, profiles, the design document,
    # compilers, generated fixture data and binaries stay out of the source ZIP.
    $dev = @('.gitattributes','.gitignore','.clang-format','Makefile','README.md','GUIDE.txt','build.ps1',
             'assets/viewer.ico','assets/viewer.rc','assets/viewer.manifest',
             'notices/README.txt','notices/GCC-COPYING.RUNTIME.txt','notices/GCC-COPYING3.txt',
             'tools/package.ps1','tools/icon.ps1','tools/test.ps1','tools/reference.ps1',
             'tests/fixtures.py','tests/verify.py','tests/metrics.py','tests/requirements.txt',
             'docs/DEPENDENCIES.md','docs/VALIDATION.md','docs/editor.png','docs/editor-light.png',
             'docs/LINUX-VALIDATION.md','docs/linux-reading.png','docs/linux-editor.png',
             'docs/results/corpus.json','linux/CMakeLists.txt','linux/NOTICE.txt','linux/README.md',
             'linux/assets.qrc','linux/pdf-viewer.png','linux/pdf-viewer.desktop',
             'linux/test.sh','linux/package.sh','linux/tests/requirements.txt','linux/tests/verify.py')
    foreach ($filter in 'src/*.cpp','src/*.h','tests/*.cpp',
                         'linux/*.cpp','linux/*.h','linux/tests/*.cpp',
                         'docs/results/preview3/*.csv','docs/results/preview3/*.json',
                         'docs/results/preview3/*.log') {
        $dev += @(Get-ChildItem -File -Path $filter | ForEach-Object { $_.FullName.Substring($root.Length+1) })
    }
    Write-ViewerArchive '.' $dev $source
    $digests = foreach ($path in $portable,$source) {
        $file = Get-Item -LiteralPath $path
        Write-Host "$($file.Name)  $($file.Length) bytes"
        (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() + '  ' + $file.Name
    }
    [IO.File]::WriteAllLines((Join-Path $root 'SHA256SUMS.txt'),[string[]]$digests,[Text.Encoding]::ASCII)
    Write-Host "$installed runtime bytes in $($runtime.Count) files, including the guide and notices"
} finally {
    Pop-Location
}
