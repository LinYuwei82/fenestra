#!/usr/bin/env pwsh
# Windows 代码签名（凭据就绪即生效）。
#
# 用法：
#   ./scripts/sign_windows.ps1 -Path build-pack/Release
#
# 两套凭据，按优先级分派：
#   1. Azure Artifact Signing（原 Trusted Signing，推荐；CA/B 新规下正规签发均为云 HSM，无裸 PFX）：
#      FNS_ATS_ENDPOINT / FNS_ATS_ACCOUNT / FNS_ATS_PROFILE 三者齐备即启用。
#      Azure 认证走 DefaultAzureCredential 环境链：AZURE_TENANT_ID / AZURE_CLIENT_ID /
#      AZURE_CLIENT_SECRET（服务主体），或预先 az login / azure/login OIDC。脚本不做登录。
#      可选：FNS_ATS_DLIB（显式指定 Azure.CodeSigning.Dlib.dll，缺则自动装客户端工具）、
#      FNS_ATS_TIMESTAMP_URL（缺省用微软 ACS TSA；ATS 证书仅 3 天有效，时间戳不可关）。
#   2. legacy PFX（自签验证流程或仍可交付 .p12 的渠道）：
#      FNS_SIGN_PFX_BASE64 / FNS_SIGN_PFX_PASSWORD（CI 用 Secrets 注入）。
# 两套凭据都缺失时跳过签名并输出 FNS_SIGNING_STATUS=unsigned，不视为失败。
#
# 可选参数：
#   -PfxBase64 / -Password  显式传入（本地自签名验证流程使用）
#   -TimestampUrl           PFX 面时间戳服务，默认 DigiCert；传空字符串可关闭
#   -Description            签名描述
#
# ATS 面依赖：Windows SDK signtool >= 10.0.2261.755（20348 SDK 自带版与 dlib 不兼容）、
# .NET 8 运行时、Artifact Signing Client Tools（winget id：Microsoft.Azure.ArtifactSigningClientTools，
# 脚本缺失时先 winget 再 MSI 直装）。
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Path,
    [string]$PfxBase64 = $env:FNS_SIGN_PFX_BASE64,
    [string]$Password = $env:FNS_SIGN_PFX_PASSWORD,
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [string]$Description = "Fenestra",
    [string]$AtsEndpoint = $env:FNS_ATS_ENDPOINT,
    [string]$AtsAccount = $env:FNS_ATS_ACCOUNT,
    [string]$AtsProfile = $env:FNS_ATS_PROFILE,
    [string]$AtsDlib = $env:FNS_ATS_DLIB,
    [string]$AtsTimestampUrl = $env:FNS_ATS_TIMESTAMP_URL
)

# #10 WP-F deprecation notice (§7/§8): kept ASCII-only (BOM-less PS5.1 safety); fns release
# orchestration sets FNS_ORCHESTRATION=1 to suppress. stderr only — stdout status: lines untouched.
if (-not $env:FNS_ORCHESTRATION) {
    [Console]::Error.WriteLine('[deprecated] scripts/sign_windows.ps1 is a legacy release entry, now only the fns release orchestration shell; prefer "fns release --dir <project>" (docs/catchup-release-chain.md sec 7/8)')
}

$ErrorActionPreference = 'Stop'
# signtool/winget 的 stderr 在 PS7.3+ 会被 Stop 当终止错误；统一降级为退出码判定。
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue) {
    $PSNativeCommandUseErrorActionPreference = $false
}

if ([string]::IsNullOrWhiteSpace($AtsTimestampUrl)) {
    $AtsTimestampUrl = 'http://timestamp.acs.microsoft.com'
}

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

function Find-DlibInRoot {
    param([string]$Root)
    if ([string]::IsNullOrWhiteSpace($Root) -or -not (Test-Path -LiteralPath $Root)) {
        return $null
    }
    $dlls = @(Get-ChildItem -LiteralPath $Root -Recurse -Filter 'Azure.CodeSigning.Dlib.dll' -ErrorAction SilentlyContinue)
    $preferred = $dlls | Where-Object { $_.FullName -match '\\x64\\' } | Select-Object -First 1
    if ($null -ne $preferred) {
        return $preferred.FullName
    }
    if ($dlls.Count -gt 0) {
        return $dlls[0].FullName
    }
    return $null
}

function Find-AtsDlib {
    if (-not [string]::IsNullOrWhiteSpace($AtsDlib)) {
        if (-not (Test-Path -LiteralPath $AtsDlib)) {
            throw "FNS_ATS_DLIB points to nothing: $AtsDlib"
        }
        return (Get-Item -LiteralPath $AtsDlib).FullName
    }
    $programFilesX86 = ${env:ProgramFiles(x86)}
    $root = ''
    if (-not [string]::IsNullOrWhiteSpace($programFilesX86)) {
        $root = Join-Path $programFilesX86 'Microsoft\ArtifactSigningClientTools'
    }
    $dlib = Find-DlibInRoot -Root $root
    if ($null -ne $dlib) {
        return $dlib
    }
    Write-Host 'Artifact Signing client tools not found; trying winget install'
    if (Get-Command winget.exe -ErrorAction SilentlyContinue) {
        & winget.exe install -e --id Microsoft.Azure.ArtifactSigningClientTools `
            --accept-package-agreements --accept-source-agreements --disable-interactivity | Out-Null
    }
    $dlib = Find-DlibInRoot -Root $root
    if ($null -ne $dlib) {
        return $dlib
    }
    Write-Host 'winget did not provide the dlib; trying direct MSI install'
    $msi = Join-Path ([System.IO.Path]::GetTempPath()) 'fns-ArtifactSigningClientTools.msi'
    Invoke-WebRequest -Uri 'https://download.microsoft.com/download/70ad2c3b-761f-4aa9-a9de-e7405aa2b4c1/ArtifactSigningClientTools.msi' `
        -OutFile $msi -UseBasicParsing
    $proc = Start-Process msiexec.exe -ArgumentList @('/i', $msi, '/quiet', '/norestart') -Wait -PassThru
    Remove-Item -LiteralPath $msi -Force -ErrorAction SilentlyContinue
    if ($proc.ExitCode -ne 0) {
        throw "ArtifactSigningClientTools MSI install failed with exit code $($proc.ExitCode)"
    }
    $dlib = Find-DlibInRoot -Root $root
    if ($null -eq $dlib) {
        throw 'Azure.CodeSigning.Dlib.dll not found after client tools install; set FNS_ATS_DLIB to its path'
    }
    return $dlib
}

$useAts = (-not [string]::IsNullOrWhiteSpace($AtsEndpoint)) -and
    (-not [string]::IsNullOrWhiteSpace($AtsAccount)) -and
    (-not [string]::IsNullOrWhiteSpace($AtsProfile))
$usePfx = (-not [string]::IsNullOrWhiteSpace($PfxBase64)) -and (-not [string]::IsNullOrWhiteSpace($Password))

if (-not $useAts -and -not $usePfx) {
    Write-Host 'no signing credentials (FNS_ATS_* / FNS_SIGN_PFX_*); skip signing'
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
    if ($useAts) {
        Write-Host "signing $($files.Count) file(s) via Azure Artifact Signing: $AtsAccount/$AtsProfile"
        $dlib = Find-AtsDlib
        $meta = [ordered]@{
            Endpoint              = $AtsEndpoint
            CodeSigningAccountName = $AtsAccount
            CertificateProfileName = $AtsProfile
        }
        if (-not [string]::IsNullOrWhiteSpace($env:GITHUB_RUN_ID)) {
            $meta['CorrelationId'] = "gh-run-$($env:GITHUB_RUN_ID)"
        }
        $metaPath = Join-Path $tempDir 'metadata.json'
        # WriteAllText = UTF-8 无 BOM，dlib 按严格 JSON 解析。
        [System.IO.File]::WriteAllText($metaPath, ($meta | ConvertTo-Json))
        foreach ($file in $files) {
            & $signTool sign /fd SHA256 /d $Description /tr $AtsTimestampUrl /td SHA256 `
                /dlib $dlib /dmdf $metaPath $file.FullName
            if ($LASTEXITCODE -ne 0) {
                throw "signtool (artifact signing) failed for $($file.FullName) with exit $LASTEXITCODE"
            }
        }
    }
    else {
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
    }
    Set-SigningStatus 'signed'
} finally {
    Remove-Item -LiteralPath $tempDir -Recurse -Force -ErrorAction SilentlyContinue
}
