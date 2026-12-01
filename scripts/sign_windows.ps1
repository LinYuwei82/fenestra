#!/usr/bin/env pwsh
# Windows 代码签名（凭据就绪即生效）。
#
# 用法：
#   ./scripts/sign_windows.ps1 -Path build-pack/Release
#   凭据来自环境变量 FNS_SIGN_PFX_BASE64 / FNS_SIGN_PFX_PASSWORD（CI 用 Secrets 注入）。
#   缺少任一凭据时跳过签名并输出 FNS_SIGNING_STATUS=unsigned，不视为失败。
#
# 可选参数：
#   -PfxBase64 / -Password  显式传入（本地自签名验证流程使用）
#   -TimestampUrl           时间戳服务，默认 DigiCert；传空字符串可关闭
#   -Description            签名描述
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Path,
    [string]$PfxBase64 = $env:FNS_SIGN_PFX_BASE64,
    [string]$Password = $env:FNS_SIGN_PFX_PASSWORD,
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [string]$Description = "Fenestra"
)

$ErrorActionPreference = 'Stop'

function Set-SigningStatus {
    param([string]$Status)
    if (-not [string]::IsNullOrEmpty($env:GITHUB_ENV)) {
        Add-Content -LiteralPath $env:GITHUB_ENV -Value "FNS_SIGNING_STATUS=$Status"
    }
    Write-Host "signing status: $Status"
}

function Find-SignTool {
    $command = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($null -ne $command) {
        return $command.Source
    }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $root = & $vswhere -latest -products * -property installationPath
        if (-not [string]::IsNullOrEmpty($root)) {
            $candidate = Get-ChildItem -LiteralPath "$root\bin" -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match '\\x64\\' } |
                Sort-Object FullName -Descending |
                Select-Object -First 1
            if ($null -ne $candidate) {
                return $candidate.FullName
            }
        }
    }
    $kits = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending |
        Select-Object -First 1
    if ($null -ne $kits) {
        return $kits.FullName
    }
    return $null
}

if ([string]::IsNullOrWhiteSpace($PfxBase64) -or [string]::IsNullOrWhiteSpace($Password)) {
    Write-Host "no signing credentials (FNS_SIGN_PFX_BASE64 / FNS_SIGN_PFX_PASSWORD); skip signing"
    Set-SigningStatus 'unsigned'
    return
}

if (-not (Test-Path -LiteralPath $Path)) {
    throw "signing target not found: $Path"
}
$target = Get-Item -LiteralPath $Path
$files = if ($target.PSIsContainer) {
    Get-ChildItem -LiteralPath $Path -Recurse -File |
        Where-Object { $_.Extension -in '.exe', '.dll' }
} else {
    @($target)
}
if (-not $files) {
    throw "no .exe/.dll found under $Path"
}

$signTool = Find-SignTool
if ($null -eq $signTool) {
    throw 'signtool.exe not found; install Windows SDK or run inside a Visual Studio environment'
}

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("fns-sign-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tempDir | Out-Null
try {
    $pfxPath = Join-Path $tempDir 'signing.pfx'
    $normalized = ($PfxBase64 -replace '\s', '')
    [System.IO.File]::WriteAllBytes($pfxPath, [Convert]::FromBase64String($normalized))

    foreach ($file in $files) {
        $arguments = @('sign', '/fd', 'SHA256', '/f', $pfxPath, '/p', $Password, '/d', $Description)
        if (-not [string]::IsNullOrWhiteSpace($TimestampUrl)) {
            $arguments += @('/tr', $TimestampUrl, '/td', 'SHA256')
        }
        $arguments += $file.FullName
        & $signTool @arguments
        if ($LASTEXITCODE -ne 0) {
            throw "signtool failed for $($file.FullName)"
        }
    }
    Set-SigningStatus 'signed'
} finally {
    Remove-Item -LiteralPath $tempDir -Recurse -Force -ErrorAction SilentlyContinue
}
