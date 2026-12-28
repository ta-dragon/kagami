# KAGAMI — external sample fetcher (Phase 0 acceptance: sample projects).
#
# Downloads real-world TUs into samples/external/ (git-ignored):
#   zlib    — small, header-heavy C library (deflate/inflate/trees/...)
#   sqlite  — amalgamation (single huge C TU) for parse stress/bench
#
# Usage:
#   pwsh tools/fetch-samples.ps1 [-Dest samples/external]

[CmdletBinding()]
param(
  [string]$Dest = ""
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue" # Invoke-WebRequest is slow without this
if (-not $Dest) {
  # $PSScriptRoot is not reliably set in param defaults (PS 5.1).
  $Dest = Join-Path (Split-Path $PSCommandPath -Parent) "..\samples\external"
}
$Dest = [System.IO.Path]::GetFullPath($Dest)
New-Item -ItemType Directory -Force -Path $Dest | Out-Null
$tmp = Join-Path $env:TEMP "kagami-samples"
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

# --- zlib -------------------------------------------------------------------
$zlibVersion = "v1.3.1"
$zlibZip = Join-Path $tmp "zlib.zip"
$zlibDst = Join-Path $Dest "zlib"
if (-not (Test-Path (Join-Path $zlibDst "deflate.c"))) {
  Write-Host "==> fetching zlib $zlibVersion"
  Invoke-WebRequest -UseBasicParsing "https://github.com/madler/zlib/archive/refs/tags/$zlibVersion.zip" -OutFile $zlibZip
  Expand-Archive $zlibZip -DestinationPath $tmp -Force
  if (Test-Path $zlibDst) { Remove-Item $zlibDst -Recurse -Force }
  # GitHub archive root is "<repo>-<tag-without-v>".
  $zdir = Get-ChildItem $tmp -Directory | Where-Object { $_.Name -like "zlib-*" } | Select-Object -First 1
  Move-Item $zdir.FullName $zlibDst
} else {
  Write-Host "==> zlib already present"
}

# --- sqlite amalgamation -----------------------------------------------------
$sqliteDst = Join-Path $Dest "sqlite"
if (-not (Test-Path (Join-Path $sqliteDst "sqlite3.c"))) {
  # Same pinned release as the product dependency (cmake/Versions.cmake).
  $pins = Get-Content -Raw (Join-Path (Split-Path $PSCommandPath -Parent) "..\cmake\Versions.cmake")
  $pin = @{}
  foreach ($m in [regex]::Matches($pins, 'set\((KAGAMI_SQLITE_\w+) "([^"]*)"\)')) {
    $pin[$m.Groups[1].Value] = $m.Groups[2].Value
  }
  Write-Host "==> fetching sqlite amalgamation $($pin.KAGAMI_SQLITE_VERSION)"
  $url = "https://www.sqlite.org/$($pin.KAGAMI_SQLITE_YEAR)/sqlite-amalgamation-$($pin.KAGAMI_SQLITE_NUMBER).zip"
  $sqlZip = Join-Path $tmp "sqlite.zip"
  Invoke-WebRequest -UseBasicParsing $url -OutFile $sqlZip
  if ((Get-FileHash $sqlZip -Algorithm SHA256).Hash -ne $pin.KAGAMI_SQLITE_SHA256) {
    throw "sqlite amalgamation hash mismatch: $url"
  }
  Expand-Archive $sqlZip -DestinationPath $tmp -Force
  if (Test-Path $sqliteDst) { Remove-Item $sqliteDst -Recurse -Force }
  New-Item -ItemType Directory -Force -Path $sqliteDst | Out-Null
  $dir = Get-ChildItem $tmp -Directory | Where-Object Name -like "sqlite-amalgamation-*" | Select-Object -First 1
  Copy-Item (Join-Path $dir.FullName "sqlite3.c") $sqliteDst
  Copy-Item (Join-Path $dir.FullName "sqlite3.h") $sqliteDst
  Copy-Item (Join-Path $dir.FullName "sqlite3ext.h") $sqliteDst
} else {
  Write-Host "==> sqlite already present"
}

# --- cJSON -------------------------------------------------------------------
$cjsonVersion = "v1.7.18"
$cjsonDst = Join-Path $Dest "cjson"
if (-not (Test-Path (Join-Path $cjsonDst "cJSON.c"))) {
  Write-Host "==> fetching cJSON $cjsonVersion"
  $cjsonZip = Join-Path $tmp "cjson.zip"
  Invoke-WebRequest -UseBasicParsing "https://github.com/DaveGamble/cJSON/archive/refs/tags/$cjsonVersion.zip" -OutFile $cjsonZip
  Expand-Archive $cjsonZip -DestinationPath $tmp -Force
  if (Test-Path $cjsonDst) { Remove-Item $cjsonDst -Recurse -Force }
  New-Item -ItemType Directory -Force -Path $cjsonDst | Out-Null
  $cdir = Get-ChildItem $tmp -Directory | Where-Object { $_.Name -like "cJSON-*" } | Select-Object -First 1
  foreach ($f in @("cJSON.c", "cJSON.h", "cJSON_Utils.c", "cJSON_Utils.h")) {
    Copy-Item (Join-Path $cdir.FullName $f) $cjsonDst
  }
} else {
  Write-Host "==> cJSON already present"
}

Write-Host "==> done: $Dest"
Get-ChildItem $Dest | ForEach-Object { "  $($_.Name)" }