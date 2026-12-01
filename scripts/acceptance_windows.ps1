# Windows 真机验收驱动：单实例/深链接、崩溃恢复、无障碍 UIA、异步 IPC。
# 用法：powershell -File scripts/acceptance_windows.ps1 -Exe <fenestra_acceptance.exe> [-OutDir <dir>]
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$OutDir = [System.IO.Path]::Combine([System.IO.Path]::GetTempPath(), "fenestra-acceptance")
)

$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $Exe)) {
    throw "acceptance executable not found: $Exe"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$script:failures = @()

function Start-App {
    param([string[]]$Arguments, [string]$Tag)
    # 直接用 .NET Process，兼容 Windows PowerShell 5.1 的 ExitCode 取值为空问题。
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $Exe
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $false
    $info.Arguments = (($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $info
    $null = $process.Start()
    Write-Verbose "[$Tag] started pid=$($process.Id)"
    return $process
}

function Wait-ForText {
    param([string]$Path, [string]$Text, [int]$TimeoutSeconds = 20)
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path -LiteralPath $Path) {
            if (Select-String -Path $Path -Pattern $Text -SimpleMatch -Quiet) { return $true }
        }
        Start-Sleep -Milliseconds 100
    }
    return $false
}

function Read-Lines {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path) { return @(Get-Content -LiteralPath $Path) }
    return @()
}

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if ($Condition) {
        Write-Host "PASS $Message"
    } else {
        $script:failures += $Message
        Write-Host "FAIL $Message"
    }
}

function Assert-Contains {
    param([string[]]$Lines, [string]$Text, [string]$Message)
    $hit = @($Lines | Where-Object { $_.Contains($Text) }).Count -gt 0
    Assert-True $hit $Message
}

function Stop-IfRunning {
    param($Process)
    if ($null -ne $Process -and -not $Process.HasExited) {
        $Process.Kill()
        $Process.WaitForExit(5000) | Out-Null
        return $true
    }
    return $false
}

$stamp = Get-Date -Format 'yyyyMMddHHmmssfff'
Write-Host "== 1. 单实例与深链接 =="
$instanceId = "fns-accept-si-$stamp"
$primaryResult = Join-Path $OutDir "single-primary.jsonl"
$secondaryResult = Join-Path $OutDir "single-secondary.jsonl"
$primary = Start-App @('--mode', 'primary', '--instance-id', $instanceId,
    '--result', $primaryResult) 'single-primary'
Assert-True (Wait-ForText $primaryResult '"name":"ready"' 25) '主实例完成初始化'
$secondary = Start-App @('--mode', 'launch', '--instance-id', $instanceId,
    '--result', $secondaryResult, 'fenestra-accept://open/doc?x=1', 'second') 'single-secondary'
$secondary.WaitForExit(25000) | Out-Null
if (Stop-IfRunning $secondary) {
    Assert-True $false '从实例未在超时内退出'
} else {
    Assert-True ($secondary.ExitCode -eq 0) "从实例退出码为 0（实际 $($secondary.ExitCode)）"
}
$primary.WaitForExit(30000) | Out-Null
if (Stop-IfRunning $primary) {
    Assert-True $false '主实例未在超时内退出'
} else {
    Assert-True ($primary.ExitCode -eq 0) "主实例退出码为 0（实际 $($primary.ExitCode)）"
}
$lines = Read-Lines $primaryResult
Assert-Contains $lines '"name":"instance.forwarded","pass":true' '主实例收到 instance.forwarded'
Assert-Contains $lines '"name":"deep_link.opened","pass":true' '主实例收到 deep_link.opened'
Assert-Contains $lines '"name":"instance.forwarded_contains_url","pass":true' '转发参数保留深链接 URL'
Assert-Contains $lines '"name":"instance.forwarded_contains_extra","pass":true' '转发参数保留额外参数'
Assert-Contains $lines '"name":"deep_link.payload","pass":true' '深链接 payload 为原始 URL'
Assert-Contains $lines '"name":"instance.window_visible","pass":true' '第一个实例窗口可见（已激活）'
Assert-Contains $lines '"name":"instance.window_restored","pass":true' '第一个实例窗口从最小化恢复'
$secondaryLines = Read-Lines $secondaryResult
Assert-Contains $secondaryLines '"name":"secondary"' '第二个进程判定为从实例'

Write-Host "== 2. 崩溃落盘与重启恢复 =="
$crashId = "fns-accept-crash-$stamp"
$crashDir = Join-Path $OutDir "crash-$stamp"
$crashResult = Join-Path $OutDir "crash-run.jsonl"
$recoverResult = Join-Path $OutDir "crash-recover.jsonl"
$crashProcess = Start-App @('--mode', 'crash', '--crash-app-id', $crashId,
    '--crash-dir', $crashDir, '--result', $crashResult) 'crash'
$crashProcess.WaitForExit(30000) | Out-Null
if (Stop-IfRunning $crashProcess) {
    Assert-True $false '崩溃进程未在超时内退出'
} else {
    Assert-True ($crashProcess.ExitCode -ne 0) "崩溃进程以非零码退出（实际 $($crashProcess.ExitCode)）"
}
$reports = @(Get-ChildItem -LiteralPath $crashDir -Filter "crash-$crashId-*.json" `
        -ErrorAction SilentlyContinue)
Assert-True ($reports.Count -ge 1) '崩溃 JSON 报告已落盘'
if ($reports.Count -ge 1) {
    $reportText = Get-Content -LiteralPath $reports[0].FullName -Raw
    Assert-True ($reportText.Contains('"detail":"unhandled exception"')) '报告记录未处理异常'
    Assert-True ($reportText.Contains('"app":"' + $crashId + '"')) '报告包含应用标识'
    $dump = [System.IO.Path]::ChangeExtension($reports[0].FullName, '.dmp')
    Assert-True (Test-Path -LiteralPath $dump) 'Windows minidump 已生成'
}
$recoverProcess = Start-App @('--mode', 'recover', '--crash-app-id', $crashId,
    '--crash-dir', $crashDir, '--result', $recoverResult) 'recover'
$recoverProcess.WaitForExit(30000) | Out-Null
if (Stop-IfRunning $recoverProcess) {
    Assert-True $false '恢复进程未在超时内退出'
} else {
    Assert-True ($recoverProcess.ExitCode -eq 0) "恢复进程退出码为 0（实际 $($recoverProcess.ExitCode)）"
}
$recoverLines = Read-Lines $recoverResult
Assert-Contains $recoverLines '"name":"crash_record.present","pass":true' 'last_crash() 读回崩溃记录'
Assert-Contains $recoverLines '"name":"crash.recovered.event","pass":true' '启动时发布 crash.recovered'
Assert-Contains $recoverLines '"name":"crash.recovered.payload_matches","pass":true' '事件 payload 与记录一致'

Write-Host "== 3+4. 无障碍 UIA 与异步 IPC =="
$a11yResult = Join-Path $OutDir "a11y-async.jsonl"
$windowName = 'Acceptance A11y Window'
$webviewName = 'Acceptance A11y WebView'
$a11yProcess = Start-App @('--mode', 'a11y', '--result', $a11yResult,
    '--a11y-name', $windowName, '--webview-name', $webviewName) 'a11y'
$a11yProcess.WaitForExit(60000) | Out-Null
if (Stop-IfRunning $a11yProcess) {
    Assert-True $false '无障碍验收进程未在超时内退出'
} else {
    Assert-True ($a11yProcess.ExitCode -eq 0) "无障碍验收退出码为 0（实际 $($a11yProcess.ExitCode)）"
}
$a11yLines = Read-Lines $a11yResult
Assert-Contains $a11yLines '"name":"async.sync_same_thread","pass":true' 'sync_ok 命令在 IPC/UI 线程内联执行'
Assert-Contains $a11yLines '"name":"async.worker_other_thread","pass":true' '普通 Worker 命令在线程池执行'
Assert-Contains $a11yLines '"name":"async.timeout_rejects","pass":true' '超时映射为 TimeoutError Promise reject'
Assert-Contains $a11yLines '"name":"async.cancel_rejects","pass":true' '取消映射为 AbortError Promise reject'
Assert-Contains $a11yLines '"name":"a11y.high_contrast_injected","pass":true' '高对比度偏好注入前端'
Assert-Contains $a11yLines '"name":"a11y.high_contrast_data_attr","pass":true' '高对比度写入 data-fns 属性'
Assert-Contains $a11yLines '"name":"a11y.page_name","pass":true' '页面可访问名称正确'
Assert-Contains $a11yLines '"name":"uia.probe","pass":true' 'UI Automation 探针成功'
Assert-Contains $a11yLines '"name":"uia.window_name","pass":true' '窗口名称在 UI Automation 中可见'
Assert-Contains $a11yLines '"name":"uia.webview_name","pass":true' 'WebView 名称在 UI Automation 中可见'

Write-Host ""
if ($script:failures.Count -gt 0) {
    Write-Host "ACCEPTANCE FAIL: $($script:failures.Count) 项"
    Write-Host "结果目录: $OutDir"
    exit 1
}
Write-Host "ACCEPTANCE PASS"
Write-Host "结果目录: $OutDir"
exit 0
