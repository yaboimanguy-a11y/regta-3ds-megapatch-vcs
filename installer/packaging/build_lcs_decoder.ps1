# Compiles stories/tools/lcs_vb_decode.cpp once for Windows CI, into
# installer/bundled/windows/lcs_vb_decode.exe. Needs a C++ compiler on
# PATH (CI sets one up, e.g. via MSVC's "Developer Command Prompt" setup
# action, or by installing a MinGW-w64 g++).
$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Resolve-Path (Join-Path $scriptDir "..\..")
$source = Join-Path $projectRoot "stories\tools\lcs_vb_decode.cpp"
$outDir = Join-Path $projectRoot "installer\bundled\windows"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$output = Join-Path $outDir "lcs_vb_decode.exe"

if (Get-Command cl -ErrorAction SilentlyContinue) {
    cl /O2 /EHsc /std:c++14 $source /Fe:$output
    if ($LASTEXITCODE -ne 0) { throw "cl failed (exit $LASTEXITCODE)" }
} elseif (Get-Command g++ -ErrorAction SilentlyContinue) {
    g++ -O3 -std=c++11 $source -o $output
    if ($LASTEXITCODE -ne 0) { throw "g++ failed (exit $LASTEXITCODE)" }
} else {
    throw "No C++ compiler (cl or g++) found on PATH."
}
if (-not (Test-Path $output)) { throw "Build did not produce $output" }

Write-Host "Built $output"
