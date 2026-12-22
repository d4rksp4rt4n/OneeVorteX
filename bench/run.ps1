# Starts the game, records frame times with PresentMon and closes the game it started.
# Usage: .\bench\run.ps1 -Label baseline [-Config RelWithDebInfo] [-Warmup 45] [-Seconds 60] [-Shots]
#   -Manual: do not start or stop the game; record the running onechanbara.exe (the user plays).
# Output: bench\results\<label>_<time>.csv (PresentMon) and .txt (process CPU time, memory).
param(
  [Parameter(Mandatory)][string]$Label,
  [string]$Config = 'RelWithDebInfo',
  [int]$Warmup = 45,
  [int]$Seconds = 60,
  [switch]$Manual,
  [switch]$Shots
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$pm = "$root\..\tools\dl\presentmon\PresentMon-2.6.1-x64.exe"
$exeDir = "$root\out\build\win-amd64\$Config"
$out = "$PSScriptRoot\results"
New-Item -ItemType Directory -Force $out | Out-Null
$stem = "$out\${Label}_$(Get-Date -Format yyyyMMdd-HHmmss)"

function Save-Shot($path) {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
}

if ($Manual) {
  $proc = Get-Process onechanbara | Select-Object -First 1
} else {
  if (Get-Process onechanbara -ErrorAction SilentlyContinue) { throw 'onechanbara.exe is already running' }
  $proc = Start-Process "$exeDir\onechanbara.exe" -ArgumentList '--play' -WorkingDirectory $exeDir -PassThru
  for ($t = 0; $t -lt $Warmup; $t += 15) {
    Start-Sleep ([Math]::Min(15, $Warmup - $t))
    if ($Shots) { Save-Shot "$stem.warm$t.png" }
  }
}
try {
  $proc.Refresh()
  $cpu0 = $proc.TotalProcessorTime; $t0 = Get-Date
  # PresentMon warns on stderr when not elevated; it still records this user's processes.
  $ErrorActionPreference = 'Continue'
  & $pm --process_id $proc.Id --timed $Seconds --terminate_after_timed --no_console_stats `
    --output_file "$stem.csv" 2>&1 | Out-Null
  $ErrorActionPreference = 'Stop'
  $proc.Refresh()
  $cpu = ($proc.TotalProcessorTime - $cpu0).TotalSeconds / ((Get-Date) - $t0).TotalSeconds
  if ($Shots) { Save-Shot "$stem.end.png" }
  "label=$Label config=$Config pid=$($proc.Id) cores_busy=$([Math]::Round($cpu,3)) " +
  "working_set_mb=$([Math]::Round($proc.WorkingSet64/1MB)) private_mb=$([Math]::Round($proc.PrivateMemorySize64/1MB)) " +
  "threads=$($proc.Threads.Count)" | Tee-Object "$stem.txt"
} finally {
  if (-not $Manual) { Stop-Process -Id $proc.Id -ErrorAction SilentlyContinue; $proc.WaitForExit(10000) | Out-Null }
}
& python "$PSScriptRoot\stats.py" "$stem.csv"
