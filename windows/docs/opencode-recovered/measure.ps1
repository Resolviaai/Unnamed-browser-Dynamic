# Measure the owned process tree (shell + our msedgewebview2 children).
# Reports Private Bytes (PrivateMemorySize64) and Working Set, medians over the sample window.
# Usage: .\measure.ps1 -Seconds 10 [-Url https://example.com]
param([int]$Seconds = 10, [string]$Url = "", [switch]$Private)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot '..\build\SearchProto.exe'
$args = @()
if ($Url) { $args += @('--bench', $Url, (Join-Path $env:TEMP 'measure-bench.json')) }
if ($Private) { $args += '--private' }
$p = Start-Process $exe -ArgumentList $args -PassThru
Write-Host "PID $($p.Id)"
$privSamples = @(); $wsSamples = @()
$end = (Get-Date).AddSeconds($Seconds)
while ((Get-Date) -lt $end) {
    $procs = Get-CimInstance Win32_Process | Where-Object {
        $_.ProcessId -eq $p.Id -or ($_.Name -eq 'msedgewebview2.exe' -and $_.CommandLine -like '*SearchProto*')
    }
    $priv = 0; $ws = 0
    foreach ($pr in $procs) {
        $gp = Get-Process -Id $pr.ProcessId -ErrorAction SilentlyContinue
        if ($gp) { $priv += $gp.PrivateMemorySize64; $ws += $gp.WorkingSet64 }
    }
    if ($priv -gt 0) { $privSamples += [math]::Round($priv/1MB,1); $wsSamples += [math]::Round($ws/1MB,1) }
    Start-Sleep -Milliseconds 500
    if ($p.HasExited) { break }
}
function Stats($a, $label) {
    if ($a.Count -eq 0) { Write-Host "$label : no samples"; return }
    $s = $a | Sort-Object
    $med = $s[[int]($s.Count/2)]
    Write-Host ("{0} : median {1} MB  min {2}  max {3}  (n={4})" -f $label, $med, $s[0], $s[-1], $s.Count)
}
Stats $privSamples 'PrivateBytes total'
Stats $wsSamples 'WorkingSet total'
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
