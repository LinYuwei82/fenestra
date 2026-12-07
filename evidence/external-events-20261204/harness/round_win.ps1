# Phase A Windows  v2issue #62026-12-04schtasks 

$ErrorActionPreference = "Continue"
$exe = "D:\Projects\ee-harness\build\Release\ee_harness.exe"
$dir = "D:\ee-round"
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$log = Join-Path $dir "round.log"
"start $(Get-Date -Format o)" | Set-Content $log
Add-Type -TypeDefinition 'using System;using System.Runtime.InteropServices;public class FnsShell{[DllImport("shell32.dll")]public static extern void SHChangeNotify(int e,int f,IntPtr a,IntPtr b);}'
function KillAll() {
    Get-Process -Name ee_harness -ErrorAction SilentlyContinue | Stop-Process -Force
    Get-Process -Name msedgewebview2 -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep 1
}
KillAll

function TopicCount([string]$file, [string]$topic) {
    if (-not (Test-Path $file)) { return -1 }
    $m = Select-String -Path $file -Pattern "`"topic`":`"$topic`"" -AllMatches
    if ($null -eq $m) { return 0 }
    return ($m | ForEach-Object { $_.Matches.Count } | Measure-Object -Sum).Sum
}
function Procs() {
    @(Get-Process -Name ee_harness -ErrorAction SilentlyContinue).Count
}
function Note([string]$s) {
    "$s" | Add-Content $log
    Write-Output $s
}
function Snap([string]$f, [string]$tag) {
    $sz = if (Test-Path $f) { (Get-Item $f).Length } else { -1 }
    Note "snap $tag exists=$(Test-Path $f) size=$sz"
    if (Test-Path $f) { Copy-Item $f "$dir\snap-$tag.jsonl" -Force }
}

# W1 URL + StartupArgs classify
$f = Join-Path $dir "w1.jsonl"; Remove-Item $f -ErrorAction SilentlyContinue
"hello" | Set-Content "$dir\doc.fnsa"
$p1 = Start-Process -FilePath $exe -ArgumentList @("fenestra-ee://cold?x=1", "$dir\doc.fnsa", "--result", $f, "--openable", "fnsa", "--lifetime", "12000") -PassThru
$p1.WaitForExit()
Note "W1 exit=$($p1.ExitCode)"
Snap $f "w1"
Note "W1 dl=$(TopicCount $f 'deep_link.opened') fo=$(TopicCount $f 'file.opened') fwd=$(TopicCount $f 'instance.forwarded')"

# W2
$fp = Join-Path $dir "w2p.jsonl"; $fs = Join-Path $dir "w2s.jsonl"
Remove-Item $fp, $fs -ErrorAction SilentlyContinue
"second" | Set-Content "$dir\p2.fnsa"
Start-Process -FilePath $exe -ArgumentList @("--result", $fp, "--openable", "fnsa", "--lifetime", "22000")
Start-Sleep 5
Start-Process -FilePath $exe -ArgumentList @("fenestra-ee://fwd?b=2", "$dir\p2.fnsa", "--result", $fs, "--openable", "fnsa", "--lifetime", "5000") -Wait
Start-Sleep 2
Snap $fp "w2p"; Snap $fs "w2s"
$secSecondary = (Test-Path $fs) -and (Select-String -Path $fs -Pattern "secondary" -Quiet)
Note "W2 primary fwd=$(TopicCount $fp 'instance.forwarded') dl=$(TopicCount $fp 'deep_link.opened') fo=$(TopicCount $fp 'file.opened') procs=$(Procs) secondary_state=$secSecondary"
KillAll

# W3 HKCU .fnsa start 
$f3 = Join-Path $dir "w3.jsonl"; Remove-Item $f3 -ErrorAction SilentlyContinue
"x3" | Set-Content "$dir\x3.fnsa"
Start-Process -FilePath $exe -ArgumentList @("--result", $f3, "--extensions-from-registry", "--apply-association", "--exe", $exe, "--lifetime", "26000")
Start-Sleep 6
"var f=[$f] fp=[$fp] fs=[$fs] f3=[$f3] f4=[$f4] f5=[$f5] log=[$log] dir=[$dir] exe=[$exe] tp=$(Test-Path $f)" | Add-Content $log
$assoc = if (reg query "HKCU\Software\Classes\.fnsa" 2>$null) { "yes" } else { "no" }
Note "W3 assoc=$assoc"
[FnsShell]::SHChangeNotify(1000,0,[IntPtr]::Zero,[IntPtr]::Zero)  # SHCNE_ASSOCCHANGED SHE 
cmd /c start "" "$dir\x3.fnsa"
Start-Sleep 4
Snap $f3 "w3"
Note "W3 fo=$(TopicCount $f3 'file.opened') fwd=$(TopicCount $f3 'instance.forwarded') procs=$(Procs)"
KillAll

# W4 Start-Process URL
$proto = "HKCU\Software\Classes\fenestra-ee"
reg add $proto /ve /d "URL:Fenestra EE Protocol" /f | Out-Null
reg add $proto /v "URL Protocol" /d '""' /f | Out-Null
[FnsShell]::SHChangeNotify(1000,0,[IntPtr]::Zero,[IntPtr]::Zero)
reg add "$proto\shell\open\command" /ve /d "`"$exe`" `"%1`"" /f | Out-Null
$f4 = Join-Path $dir "w4.jsonl"; Remove-Item $f4 -ErrorAction SilentlyContinue
Start-Process -FilePath $exe -ArgumentList @("--result", $f4, "--openable", "fnsa", "--lifetime", "22000")
Start-Sleep 5
Start-Process "fenestra-ee://win?url=9"
Start-Sleep 4
Snap $f4 "w4"
Note "W4 dl=$(TopicCount $f4 'deep_link.opened') fwd=$(TopicCount $f4 'instance.forwarded') procs=$(Procs)"


$f5 = Join-Path $dir "w5.jsonl"; Remove-Item $f5 -ErrorAction SilentlyContinue
Start-Process -FilePath $exe -ArgumentList @("--unregister-association", "--exe", $exe, "--result", $f5) -Wait
reg delete $proto /f | Out-Null
KillAll
$assocLeft = if (reg query "HKCU\Software\Classes\.fnsa" 2>$null) { "yes" } else { "no" }
Snap $f5 "w5"
"dirsnap:" | Add-Content $log
(Get-ChildItem $dir | ForEach-Object { $_.Name + ":" + $_.Length }) -join "," | Add-Content $log
Note "cleanup procs=$(Procs) assoc_left=$assocLeft unregister=$(if (Test-Path $f5) { 'ok' } else { 'missing' })"
"done $(Get-Date -Format o)" | Add-Content $log
