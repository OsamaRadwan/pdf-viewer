[CmdletBinding()]
param([ValidateSet('app','prepare','probe','tests','package','ui','bench')][string]$Target = 'app',
      [ValidateRange(1,16)][int]$Jobs = 4)
$ErrorActionPreference = 'Stop'
$oldPath = $env:Path
$oldTmp = $env:TMP
$oldTemp = $env:TEMP
Push-Location -LiteralPath $PSScriptRoot

function Expand-Dependency($file, $url, $hash, $directory) {
    if (!(Test-Path -LiteralPath $file) -or (Get-FileHash -LiteralPath $file).Hash -ne $hash) {
        curl.exe --fail --silent --show-error --location --proto '=https' --proto-redir '=https' --retry 3 --max-time 600 --output $file $url
        if ($LASTEXITCODE -or (Get-FileHash -LiteralPath $file).Hash -ne $hash) { throw "Could not verify $file" }
    }
    New-Item -ItemType Directory -Force $directory | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xf $file -C $directory
    if ($LASTEXITCODE) { throw "Could not extract $file" }
}

try {
    New-Item -ItemType Directory -Force .build,dist | Out-Null
    $env:TMP = $env:TEMP = (Resolve-Path .build).Path
    if (!(Test-Path -LiteralPath '.build/w64devkit/VERSION.txt') -or
        (Get-Content '.build/w64devkit/VERSION.txt' -Raw).Trim() -ne '2.12.0') {
        Expand-Dependency '.build/w64devkit.7z.exe' 'https://github.com/skeeto/w64devkit/releases/download/v2.12.0/w64devkit-x64-2.12.0.7z.exe' '1d4842404cc394b15e49978707e8995c8ba29da366bcd2c34561381ddd556d5e' '.build'
    }
    $dllHash = '6cf559f7cfc9b780802a2416494b3b3043f67be8e09b08037a3b35e6a7002f8b'
    if (!(Test-Path -LiteralPath '.build/pdfium/bin/pdfium.dll') -or
        (Get-FileHash -LiteralPath '.build/pdfium/bin/pdfium.dll').Hash -ne $dllHash) {
        Expand-Dependency '.build/pdfium-win-x64.tgz' 'https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/8206/pdfium-win-x64.tgz' '6b24b1d1247e2471ef90042546ec8500bffc3d6948b03c367bc148e87dd45489' '.build/pdfium'
    }
    if ((Get-FileHash -LiteralPath '.build/pdfium/bin/pdfium.dll').Hash -ne $dllHash) { throw 'Unexpected PDFium build' }
    foreach ($flag in 'pdf_enable_v8','pdf_enable_xfa','is_component_build','is_debug') {
        if (!(Select-String -LiteralPath '.build/pdfium/args.gn' -Pattern "^$flag = false$" -Quiet)) { throw "Unexpected PDFium flag $flag" }
    }
    $env:Path = "$PSScriptRoot\.build\w64devkit\bin;$oldPath"
    foreach ($d in '.build','dist') {
        $dest = Join-Path $d 'pdfium.dll'
        if (!(Test-Path -LiteralPath $dest) -or (Get-FileHash -LiteralPath $dest).Hash -ne $dllHash) {
            Copy-Item -LiteralPath '.build/pdfium/bin/pdfium.dll' -Destination $dest -Force
        }
    }
    if ($Target -eq 'prepare') { return }
    $goal = if ($Target -eq 'package') { 'app' } else { $Target }
    & "$PSScriptRoot\.build\w64devkit\bin\make.exe" "-j$Jobs" $goal
    if ($LASTEXITCODE) { throw "Build failed ($goal)" }
    if ($Target -eq 'package') { & "$PSScriptRoot\tools\package.ps1" }
} finally {
    $env:Path = $oldPath
    $env:TMP = $oldTmp
    $env:TEMP = $oldTemp
    Pop-Location
}
