Add-Type -Namespace W -Name HK -MemberDefinition '[System.Runtime.InteropServices.DllImport("user32.dll",SetLastError=true)] public static extern bool RegisterHotKey(IntPtr h, int id, uint mods, uint vk); [System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool UnregisterHotKey(IntPtr h, int id);'
$ok = [W.HK]::RegisterHotKey([IntPtr]::Zero, 0xB001, 3, 0x7B)
if ($ok) {
    Write-Output "THREAD_LOCAL=OK"
    [void][W.HK]::UnregisterHotKey([IntPtr]::Zero, 0xB001)
} else {
    $gle = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
    Write-Output "THREAD_LOCAL=FAIL gle=$gle"
}
Write-Output "SESSION=$((Get-Process -Id $PID).SessionId)"
Write-Output "PS_END"
