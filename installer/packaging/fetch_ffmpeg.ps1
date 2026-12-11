# Downloads a static ffmpeg build for Windows CI and verifies it against
# installer/packaging/ffmpeg-hashes.txt before placing it at
# installer/bundled/windows/ffmpeg.exe. See installer/bundled/README.md.
$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectRoot = Resolve-Path (Join-Path $scriptDir "..\..")
$hashesFile = Join-Path $scriptDir "ffmpeg-hashes.txt"

$line = Get-Content $hashesFile | Where-Object { $_ -match '^windows\s' } | Select-Object -First 1
if (-not $line) { throw "No pin for windows in $hashesFile" }
$fields = $line -split '\s+'
$url = $fields[2]
$sha256 = $fields[3]

if ($url -eq "UNVERIFIED" -or $sha256 -eq "UNVERIFIED") {
    throw "ffmpeg-hashes.txt still has a placeholder for windows. Pin a real version/url/sha256 before running this in CI."
}

$outDir = Join-Path $projectRoot "installer\bundled\windows"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$workDir = New-Item -ItemType Directory -Force -Path (Join-Path $env:TEMP ([System.IO.Path]::GetRandomFileName()))
$archive = Join-Path $workDir "ffmpeg-download.zip"

Invoke-WebRequest -Uri $url -OutFile $archive
$actual = (Get-FileHash -Algorithm SHA256 $archive).Hash.ToLower()
if ($actual -ne $sha256.ToLower()) {
    throw "SHA-256 mismatch for $url (expected $sha256, got $actual)"
}

Expand-Archive -Path $archive -DestinationPath $workDir -Force
$exe = Get-ChildItem -Path $workDir -Recurse -Filter "ffmpeg.exe" | Select-Object -First 1
Copy-Item $exe.FullName (Join-Path $outDir "ffmpeg.exe") -Force
Remove-Item -Recurse -Force $workDir

Write-Host "Installed $outDir\ffmpeg.exe"
