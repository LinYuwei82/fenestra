#!/usr/bin/env pwsh
# 自签名证书本地验证：创建临时 Code Signing 证书 → 签名副本 → 校验签名者指纹 → 清理。
# 不接触任何真实发布凭据，也不会修改构建产物本身。
#
# 用法：
#   ./scripts/test_windows_signing.ps1 -Binary build-pack/Release/fns.exe
[CmdletBinding()]
param(
    [string]$Binary = "build-pack/Release/fns.exe",
    [string]$Subject = "CN=Fenestra Local Signing Test"
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Binary)) {
    throw "binary not found: $Binary (build fns_cli first)"
}

$certificate = New-SelfSignedCertificate `
    -Type CodeSigningCert `
    -Subject $Subject `
    -CertStoreLocation 'Cert:\CurrentUser\My' `
    -KeyExportPolicy Exportable `
    -NotAfter (Get-Date).AddDays(1)
$password = [guid]::NewGuid().ToString('N')
$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("fns-selfsign-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tempDir | Out-Null
$pfxPath = Join-Path $tempDir 'self-signed.pfx'
$signedCopy = Join-Path $tempDir ("signed-" + [System.IO.Path]::GetFileName($Binary))

try {
    $secure = ConvertTo-SecureString -String $password -Force -AsPlainText
    Export-PfxCertificate -Cert $certificate -FilePath $pfxPath -Password $secure | Out-Null
    Copy-Item -LiteralPath $Binary -Destination $signedCopy

    $pfxBase64 = [Convert]::ToBase64String([System.IO.File]::ReadAllBytes($pfxPath))
    & (Join-Path $PSScriptRoot 'sign_windows.ps1') `
        -Path $signedCopy `
        -PfxBase64 $pfxBase64 `
        -Password $password `
        -TimestampUrl "" `
        -Description "Fenestra self-signed test"
    if ($LASTEXITCODE -ne 0) {
        throw "sign_windows.ps1 failed with exit code $LASTEXITCODE"
    }

    $signature = Get-AuthenticodeSignature -LiteralPath $signedCopy
    if ($null -eq $signature.SignerCertificate) {
        throw 'no signer certificate on signed binary'
    }
    if ($signature.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) {
        throw "signer thumbprint mismatch: $($signature.SignerCertificate.Thumbprint)"
    }
    if ($signature.Status -eq 'NotSigned') {
        throw 'binary is not signed'
    }
    # 自签名根不在受信任存储中，Status 通常为 UnknownError；只要签名结构与证书匹配即通过。
    Write-Host "self-signed signing OK: status=$($signature.Status) thumbprint=$($certificate.Thumbprint)"
} finally {
    Remove-Item -LiteralPath $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($certificate.Thumbprint)" -Force -ErrorAction SilentlyContinue
}
