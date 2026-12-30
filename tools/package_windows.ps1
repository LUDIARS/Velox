# Windows の配布一式を作る。ほかのコンピューターで動くように、OpenSSL と Visual C++ の
# ランタイムを同じフォルダーに置き、部品のライセンスを 1 つのファイルにまとめる。
# 使い方: pwsh tools/package_windows.ps1 -Bin build/windows/bin/Release -Deps deps -Out package
param(
    [Parameter(Mandatory)][string]$Bin,
    [Parameter(Mandatory)][string]$Deps,
    [Parameter(Mandatory)][string]$Out,
    [string]$OpenSsl = "$env:ProgramFiles\OpenSSL"
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
New-Item -ItemType Directory -Force $Out | Out-Null

# 足りないものがあれば、欠けたまま配らずに止める。
function Find-One([string]$pattern) {
    $found = @(Get-Item $pattern -ErrorAction SilentlyContinue)
    if (-not $found) { throw "見つかりません: $pattern" }
    $found[0].FullName
}

Copy-Item "$Bin\velox.exe", "$Bin\*.dll", "$root\LICENSE" $Out
Copy-Item (Find-One "$OpenSsl\bin\libcrypto-3-x64.dll") $Out

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$crt = Get-Item "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" | Sort-Object FullName | Select-Object -Last 1
if (-not $crt) { throw "Visual C++ の再頒布用ランタイムがありません: $vs" }
foreach ($name in 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
    Copy-Item (Find-One "$($crt.FullName)\$name") $Out
}

# velox.exe に入る、LUDIARS の外の部品。
$parts = [ordered]@{
    'GLFW'          = "$Deps\glfw-src\LICENSE*"
    'MD4C'          = "$Deps\md4c-src\LICENSE*"
    'miniaudio'     = "$Deps\miniaudio-src\LICENSE*"
    'nlohmann/json' = "$Deps\json-src\LICENSE.MIT"
    'OpenSSL'       = "$OpenSsl\LICENSE*"
    'PCRE2 (sljit を含む)' = "$Deps\pcre2-src\LICENCE*"
    'RE2'           = "$Deps\re2-src\LICENSE*"
    'toml++'        = "$Deps\tomlplusplus-src\LICENSE*"
    'tree-sitter'   = "$Deps\treesitter-src\LICENSE*"
    'ICU (tree-sitter)' = "$Deps\treesitter-src\lib\src\unicode\LICENSE*"
    'tree-sitter-cpp'   = "$Deps\treesitter_cpp-src\LICENSE*"
    'WebView2 SDK'  = "$Deps\webview2_sdk-src\LICENSE*"
    'whisper.cpp / ggml' = "$Deps\whisper-src\LICENSE*"
}
$text = @(
    'Velox が取り込んでいる部品のライセンス', '',
    'Velox と LUDIARS の部品 (Pictor、Lorica、Lapilli、Tela、Canalis): Copyright (c) 2026 LUDIARS',
    'Microsoft Visual C++ ランタイム (msvcp140.dll、vcruntime140*.dll): Copyright (c) Microsoft Corporation.',
    'Visual Studio の再頒布可能コードとして同梱しています。'
)
foreach ($part in $parts.GetEnumerator()) {
    $text += '', ('=' * 72), $part.Key, ('=' * 72), ''
    $text += Get-Content (Find-One $part.Value) -Encoding utf8
}
$text | Set-Content "$Out\THIRD_PARTY_LICENSES.txt" -Encoding utf8BOM
Get-ChildItem $Out | Select-Object Name, Length | Out-Host
