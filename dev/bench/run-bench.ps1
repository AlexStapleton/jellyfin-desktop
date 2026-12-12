# Run the libmpv benchmark: every scenario with each libmpv build, several
# rounds, and print medians. See dev/bench/README.md.
#
#   run-bench.ps1 -Bench mpvbench.exe -Media <dir> -Primary <dll> -Fallback <dll>
#                 [-Rounds 5] [-Csv results.csv] [-Summary summary.md]
#
# The order of the two builds alternates from round to round (A B, B A, ...)
# so a runner that speeds up or slows down during the job affects both alike.
# One untimed warm-up run per build reads the files into the cache first.
param(
  [Parameter(Mandatory)] [string]$Bench,
  [Parameter(Mandatory)] [string]$Media,
  [Parameter(Mandatory)] [string]$Primary,
  [Parameter(Mandatory)] [string]$Fallback,
  [int]$Rounds = 5,
  [string]$Csv = 'results.csv',
  [string]$Summary = 'summary.md'
)
$ErrorActionPreference = 'Stop'

# name, file, extra mpv options
$scenarios = @(
  @('H.264 1080p', 'h264-1080p.mkv', @()),
  @('H.264 1080p, 1 thread', 'h264-1080p.mkv', @('vd-lavc-threads=1')),
  @('HEVC 10-bit 1080p', 'hevc10-1080p.mkv', @()),
  @('HEVC 10-bit 1080p, 1 thread', 'hevc10-1080p.mkv', @('vd-lavc-threads=1')),
  @('HEVC 10-bit 2160p', 'hevc10-2160p.mkv', @()),
  @('AV1 10-bit 1080p', 'av1-1080p.mkv', @()),
  @('VP9 1080p', 'vp9-1080p.webm', @()),
  @('E-AC-3 5.1 to stereo 44.1 kHz', 'eac3-5.1.mkv', @('audio-channels=stereo', 'audio-samplerate=44100'))
)
$builds = [ordered]@{ 'x86-64-v3' = $Primary; 'x86-64' = $Fallback }

function Invoke-Bench([string]$dll, [string]$file, [string[]]$opts) {
  $out = & $Bench $dll (Join-Path $Media $file) @opts 2>&1
  if ($LASTEXITCODE -ne 0) { throw "mpvbench failed ($LASTEXITCODE) on $file with ${dll}: $out" }
  $line = @($out | Where-Object { "$_" -match '^wall_ms=' })[0]
  $r = @{}
  foreach ($kv in "$line".Split(' ')) { $k, $v = $kv.Split('='); $r[$k] = [double]$v }
  if ($r.dropped -ne 0) { throw "$file with $dll dropped $($r.dropped) frames" }
  return $r
}

function Median([double[]]$xs) {
  $s = $xs | Sort-Object
  $n = $s.Count
  if ($n % 2) { return $s[($n - 1) / 2] }
  return ($s[$n / 2 - 1] + $s[$n / 2]) / 2
}

$rows = New-Object System.Collections.Generic.List[object]
foreach ($sc in $scenarios) {
  $name, $file, $opts = $sc
  foreach ($b in $builds.Keys) { $null = Invoke-Bench $builds[$b] $file $opts }  # warm-up
  for ($round = 1; $round -le $Rounds; $round++) {
    $order = @($builds.Keys)
    if ($round % 2 -eq 0) { [array]::Reverse($order) }
    foreach ($b in $order) {
      $r = Invoke-Bench $builds[$b] $file $opts
      $rows.Add([pscustomobject]@{
        scenario = $name; build = $b; round = $round
        wall_ms = $r.wall_ms; cpu_ms = $r.cpu_ms; pos_s = $r.pos_s
      })
      Write-Host ("{0,-32} {1,-10} round {2}: wall {3,6} ms, cpu {4,6} ms, pos {5} s" -f `
        $name, $b, $round, $r.wall_ms, $r.cpu_ms, $r.pos_s)
    }
  }
}
$rows | Export-Csv -NoTypeInformation -Path $Csv

$cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1)
$md = @()
$md += "CPU: $($cpu.Name.Trim()), $($cpu.NumberOfCores) cores, $($cpu.NumberOfLogicalProcessors) threads. $Rounds rounds, medians."
$md += ''
$md += '| Scenario | Wall x86-64-v3 (ms) | Wall x86-64 (ms) | Wall change | CPU x86-64-v3 (ms) | CPU x86-64 (ms) | CPU change |'
$md += '| --- | ---: | ---: | ---: | ---: | ---: | ---: |'
# Change = v3 / x86-64 - 1, the median of the per-round ratios, with the
# lowest and highest round in brackets to show the noise.
function Change([object[]]$sel, [string]$field) {
  $ratios = @()
  for ($round = 1; $round -le $Rounds; $round++) {
    $a = ($sel | Where-Object { $_.round -eq $round -and $_.build -eq 'x86-64-v3' }).$field
    $b = ($sel | Where-Object { $_.round -eq $round -and $_.build -eq 'x86-64' }).$field
    $ratios += ($a / $b - 1) * 100
  }
  $lo = ($ratios | Measure-Object -Minimum).Minimum
  $hi = ($ratios | Measure-Object -Maximum).Maximum
  return ('{0:+0.0;-0.0}% ({1:+0.0;-0.0} to {2:+0.0;-0.0})' -f (Median $ratios), $lo, $hi)
}
foreach ($sc in $scenarios) {
  $name = $sc[0]
  $sel = @($rows | Where-Object { $_.scenario -eq $name })
  $m = @{}
  foreach ($b in $builds.Keys) {
    $mine = $sel | Where-Object { $_.build -eq $b }
    $m["$b wall"] = Median ($mine | ForEach-Object { $_.wall_ms })
    $m["$b cpu"] = Median ($mine | ForEach-Object { $_.cpu_ms })
  }
  $md += ('| {0} | {1:N0} | {2:N0} | {3} | {4:N0} | {5:N0} | {6} |' -f `
    $name, $m['x86-64-v3 wall'], $m['x86-64 wall'], (Change $sel 'wall_ms'),
    $m['x86-64-v3 cpu'], $m['x86-64 cpu'], (Change $sel 'cpu_ms'))
}
$md += ''
$md += 'Negative percentages: the x86-64-v3 (AVX2) build is faster or uses less CPU.'
$md | Set-Content -Path $Summary -Encoding utf8
$md | ForEach-Object { Write-Host $_ }
