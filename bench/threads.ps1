# CPU time per thread of onechanbara.exe over a window, with the thread names.
# Usage: .\bench\threads.ps1 [-Seconds 30]   (the game must be running)
param([int]$Seconds = 30)
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class TN {
  [DllImport("kernel32")] static extern IntPtr OpenThread(int a, bool i, int id);
  [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32")] static extern int GetThreadDescription(IntPtr h, out IntPtr s);
  [DllImport("kernel32")] static extern IntPtr LocalFree(IntPtr p);
  public static string Name(int id) {
    IntPtr h = OpenThread(0x1000, false, id); if (h == IntPtr.Zero) return "?";
    IntPtr s; string n = "";
    if (GetThreadDescription(h, out s) >= 0) { n = Marshal.PtrToStringUni(s); LocalFree(s); }
    CloseHandle(h); return n;
  }
}
'@
$p = Get-Process onechanbara
$t0 = @{}; foreach ($t in $p.Threads) { try { $t0[$t.Id] = $t.TotalProcessorTime.TotalMilliseconds } catch {} }
Start-Sleep $Seconds
$p.Refresh()
$rows = foreach ($t in $p.Threads) {
  try { $ms = $t.TotalProcessorTime.TotalMilliseconds - $t0[$t.Id] } catch { continue }
  [pscustomobject]@{ Tid = $t.Id; Name = [TN]::Name($t.Id); PctCore = [Math]::Round($ms / ($Seconds * 10), 1) }
}
$rows | Sort-Object PctCore -Descending | Select-Object -First 15 | Format-Table -AutoSize | Out-String -Width 200
