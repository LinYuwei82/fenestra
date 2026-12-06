param(
    [string]$Mode = "race",
    [string]$Exe = "D:\fns23\wp22\build\Release\wp22_main.exe",
    [string]$Out = "D:\fns23\wp22\out.log"
)
# fenestra#22 desktop watchdog v3: verdict lines in separate .wd file (never the
# exe-held stdout file). Heartbeat line per poll tick diagnoses scheduler quirks.
$wd = $Out + ".wd"
Set-Content -Path $wd -Value ("WD BEGIN " + (Get-Date).ToString("HH:mm:ss"))
$p = Start-Process -FilePath $Exe -ArgumentList $Mode -RedirectStandardOutput $Out -RedirectStandardError ($Out + ".err") -PassThru
Set-Content -Path $wd -Append -Value ("WD STARTED pid=" + $p.Id + " " + (Get-Date).ToString("HH:mm:ss"))
$n = 0
while ($n -lt 120) {
    Start-Sleep -Milliseconds 500
    $p.Refresh()
    if ($p.HasExited) { break }
    $n = $n + 1
    if (($n % 10) -eq 0) {
        Add-Content -Path $wd -Value ("WD TICK n=" + $n + " " + (Get-Date).ToString("HH:mm:ss"))
    }
}
$p.Refresh()
if ($p.HasExited) {
    Add-Content -Path $wd -Value ("WD NATURAL rc=" + $p.ExitCode)
} else {
    Add-Content -Path $wd -Value ("WD HANG " + (Get-Date).ToString("HH:mm:ss"))
    $killArgs = "/F /PID " + $p.Id.ToString()
    & taskkill $killArgs.Split(" ") 2>&1 | Out-Null
    Add-Content -Path $wd -Value "WD KILLED-CLEANUP"
}
Add-Content -Path $wd -Value "WD END"
