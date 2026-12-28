# Clone the committed HEAD into an empty directory and configure, build and test
# it with the CMake presets: no fetched samples, no leftover build tree
# (docs/review/0001 R29). Uncommitted changes are not checked.
#
#   pwsh tools/check-clean-build.ps1 [-WorkRoot <dir>] [-Parallel N] [-TestJobs N] [-Keep]

[CmdletBinding()]
param(
  [string]$WorkRoot = "",
  [int]$Parallel = 0,   # 0 = the build tool's default
  [int]$TestJobs = 4,
  [switch]$Keep
)

$ErrorActionPreference = 'Stop'
if (-not $WorkRoot) { $WorkRoot = [IO.Path]::GetTempPath() }
$repo = [IO.Path]::GetFullPath((Join-Path (Split-Path $PSCommandPath -Parent) '..'))

# cmake / ctest from PATH, otherwise the copy bundled with Visual Studio.
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  $vs = & $vswhere -latest -version '[17,18)' -property installationPath
  $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
}
$ctest = Join-Path (Split-Path $cmake -Parent) 'ctest.exe'

# Short name: MSBuild paths under the clone come close to MAX_PATH.
$work = Join-Path $WorkRoot ('kc-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
git clone --quiet $repo $work
if ($LASTEXITCODE) { throw 'git clone failed' }

$oldTemp = $env:TEMP
$oldTmp = $env:TMP
Push-Location $work
try {
  & $cmake --list-presets
  if ($LASTEXITCODE) { throw 'cmake --list-presets failed' }
  & $cmake --preset default
  if ($LASTEXITCODE) { throw 'configure failed' }
  if ($Parallel -gt 0) {
    & $cmake --build --preset default --parallel $Parallel
  } else {
    & $cmake --build --preset default --parallel
  }
  if ($LASTEXITCODE) { throw 'build failed' }
  # Tests get their own TEMP so concurrent runs cannot collide.
  $env:TEMP = Join-Path $work 'build\tmp'
  $env:TMP = $env:TEMP
  New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
  & $ctest --preset default -E sqlite -j $TestJobs
  if ($LASTEXITCODE) { throw 'tests failed' }
  Write-Host '==> clean build OK'
} finally {
  Pop-Location
  $env:TEMP = $oldTemp
  $env:TMP = $oldTmp
  if ($Keep) {
    Write-Host "==> kept: $work"
  } else {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
  }
}
