# fns18 cross-probe v2: C#-driven enumeration from PS5.1 (its own DPI context).
$src = @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class XP {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] static extern IntPtr GetWindowDpiAwarenessContext(IntPtr h);
  [DllImport("user32.dll")] static extern int GetAwarenessFromDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] static extern IntPtr GetDpiAwarenessContextForProcess(IntPtr p);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
  static uint _pid;
  static List<string> _lines = new List<string>();
  static bool Cb(IntPtr h, IntPtr l) {
    uint pid; GetWindowThreadProcessId(h, out pid);
    if (pid != _pid || !IsWindowVisible(h)) return true;
    var cls = new StringBuilder(256); GetClassNameW(h, cls, 256);
    var tit = new StringBuilder(256); GetWindowTextW(h, tit, 256);
    if (cls.ToString() != "FenestraWindow") return true;
    RECT r; GetWindowRect(h, out r);
    int aw = GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(h));
    uint dpi = GetDpiForWindow(h);
    _lines.Add(string.Format("ENUM hwnd=0x{0:X} title=[{1}] rect={2}x{3}@({4},{5}) winAw={6} dpi={7}",
      (long)h, tit.ToString(), r.R-r.L, r.B-r.T, r.L, r.T, aw, dpi));
    return true;
  }
  public static string Run(uint pid) {
    _pid = pid; _lines.Clear();
    EnumWindows(Cb, IntPtr.Zero);
    int paw = GetAwarenessFromDpiAwarenessContext(GetDpiAwarenessContextForProcess(GetCurrentProcess()));
    _lines.Add(string.Format("PS_PROC awareness={0} (0=UNAWARE 1=SYSTEM 2=PER_MONITOR)", paw));
    return string.Join("\n", _lines.ToArray());
  }
}
"@
Add-Type -TypeDefinition $src -Language CSharp
$p = Get-Process fns18_repro -ErrorAction SilentlyContinue | Select-Object -First 1
if ($null -eq $p) { Write-Output "NO_TARGET_PROCESS"; exit }
[XP]::Run([uint32]$p.Id)
Add-Type -AssemblyName System.Windows.Forms
$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$w = [System.Windows.Forms.SystemInformation]::WorkingArea
Write-Output ("PS_BOUNDS=" + $b.Width + "x" + $b.Height + "@(" + $b.X + "," + $b.Y + ") WORKING=" + $w.Width + "x" + $w.Height)
