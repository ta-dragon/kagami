# T-71 acceptance benchmark: full analysis and one-file incremental scan.
# Fast mode uses the two internal fixtures for the normal CTest smoke. Default
# mode uses the real zlib and cJSON sample projects and writes a CSV record.
param(
  [string]$Root = (Split-Path $PSScriptRoot -Parent),
  [string]$Kagami = "",
  [string]$Out = "",
  [switch]$Fast,
  [uint32]$Jobs = 1
)

$ErrorActionPreference = 'Stop'
if (-not $Kagami) { $Kagami = Join-Path $Root 'build/src/Debug/kagami.exe' }
if (-not $Out) { $Out = Join-Path $Root 'docs/impl/acceptance-t71.csv' }
$fullLimitMs = 900000   # roadmap 05 section 3.2: 15 minutes
$incrementalLimitMs = 60000 # roadmap 05 section 3.2: one-file incremental <= 60 s
$projects = if ($Fast) {
  @('tests/fixtures/cli', 'tests/fixtures/p1/unused')
} else {
  @('samples/external/zlib', 'samples/external/cjson')
}
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ('kagami-t71-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $tempRoot | Out-Null
$outParent = Split-Path $Out -Parent
if ($outParent) { New-Item -ItemType Directory -Force -Path $outParent | Out-Null }
$utf8 = New-Object System.Text.UTF8Encoding($false)

function Invoke-Incremental {
  param([string]$Dir, [string]$Db, [string]$Snapshot)
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  $output = & $Kagami incremental $Dir --db $Db --snapshot $Snapshot 2>&1
  $exit = $LASTEXITCODE
  $sw.Stop()
  [pscustomobject]@{ Output = $output; Exit = $exit; Ms = [long]$sw.ElapsedMilliseconds }
}

$records = @()
for ($index = 0; $index -lt $projects.Count; ++$index) {
  $projectName = $projects[$index]
  $projectPath = Join-Path $Root $projectName
  $fullReport = Join-Path $tempRoot ("full-$index.json")
  $fullArgs = @('analyze', $projectPath, '--no-store', '--out', $fullReport, '--format', 'json',
                '--jobs', [string]$Jobs,
                # Timing benchmark: zlib's POSIX/legacy contrib TUs do not parse
                # on Windows; they are listed, not treated as a failed run.
                '--allow-partial')
  if (-not $Fast) {
    $fullArgs += '--clang-arg'
    $fullArgs += '-I' + $projectPath
  }
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  $fullOutput = & $Kagami @fullArgs 2>&1
  $fullExit = $LASTEXITCODE
  $sw.Stop()
  $fullMs = [long]$sw.ElapsedMilliseconds
  $fullPass = ($fullExit -eq 0 -and $fullMs -le $fullLimitMs)

  $copyRoot = Join-Path $tempRoot ("project-$index")
  New-Item -ItemType Directory -Force -Path $copyRoot | Out-Null
  if (Test-Path $projectPath) {
    Copy-Item -Path (Join-Path $projectPath '*') -Destination $copyRoot -Recurse -Force
  }
  $db = Join-Path $tempRoot ("incremental-$index.sqlite")
  $snapshot = "t71-$index"
  $seed = Invoke-Incremental $copyRoot $db $snapshot
  $unchanged = Invoke-Incremental $copyRoot $db $snapshot
  $candidate = Get-ChildItem -Recurse -Filter *.c -Path $copyRoot |
    Select-Object -First 1
  if ($candidate) {
    $content = [IO.File]::ReadAllText($candidate.FullName, [Text.Encoding]::UTF8)
    $content += "`n/* T-71 incremental change $index */`n"
    [IO.File]::WriteAllText($candidate.FullName, $content, $utf8)
  }
  $changed = Invoke-Incremental $copyRoot $db $snapshot
  $incrementalMs = $changed.Ms
  $incrementalPass = ($seed.Exit -eq 0 -and $unchanged.Exit -eq 0 -and
                      $unchanged.Ms -le $incrementalLimitMs -and $changed.Exit -eq 0 -and
                      $changed.Ms -le $incrementalLimitMs -and $null -ne $candidate)
  $records += [pscustomobject]@{
    Project = $projectName
    FullMs = $fullMs
    IncrementalMs = $incrementalMs
    FullPass = $fullPass
    IncrementalPass = $incrementalPass
  }
}

$lines = @(
  '# T-71 acceptance record (roadmap 05 section 3.2)',
  "# full_limit_ms=$fullLimitMs",
  "# incremental_limit_ms=$incrementalLimitMs",
  'project,full_ms,incremental_ms,full_pass,incremental_pass'
)
foreach ($record in $records) {
  $fullText = if ($record.FullPass) { 'true' } else { 'false' }
  $incrementalText = if ($record.IncrementalPass) { 'true' } else { 'false' }
  $lines += ('{0},{1},{2},{3},{4}' -f $record.Project, $record.FullMs,
             $record.IncrementalMs, $fullText, $incrementalText)
}
[IO.File]::WriteAllText($Out, ($lines -join "`n") + "`n", $utf8)
"acceptance: full_limit_ms=$fullLimitMs incremental_limit_ms=$incrementalLimitMs record=$Out"
Get-Content $Out
