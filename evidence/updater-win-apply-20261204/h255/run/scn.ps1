# WP4 H255 scenario runner (fenestra#17 §8)
$ErrorActionPreference = 'Continue'
$PUB = '2db225c91e65ff25c90b1791d9be8750b8f7c70f920c657b03cfa2e9d83bee06'
$B='D:\wp4\build'; $APP='D:\wp4\app'; $RUN='D:\wp4\run'
if (-not (Test-Path $RUN)) { New-Item -ItemType Directory -Path $RUN | Out-Null }

function Clean-App([bool]$seed) {
  if (Test-Path $APP) { Remove-Item "$APP\*" -Recurse -Force -ErrorAction SilentlyContinue }
  else { New-Item -ItemType Directory -Path $APP | Out-Null }
  if ($seed) { Copy-Item "$B\app_old.exe" "$APP\app.exe" -Force }
}

function Start-Resident {
  $p = Start-Process "$APP\app.exe" -ArgumentList '--resident',"$RUN\resident.json",'180' -PassThru -WindowStyle Hidden
  Start-Sleep -Seconds 2
  Write-Output ("resident pid=" + $p.Id)
}

function Show-Installs {
  Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\wp4-app' -ErrorAction SilentlyContinue |
    Select-Object DisplayName, DisplayVersion, InstallLocation | Format-List | Out-String | Write-Output
}

function Run-Harness([string]$tag, [string]$manifest, [string]$state) {
  $log = "$RUN\$tag.log"
  $a = @('full', '--url', "http://127.0.0.1:8901/$manifest", '--pub', $PUB, '--cur', '0.3.1',
         '--state', "$RUN\$state", '--dl', "$RUN\$tag-pkg.exe",
         '--inst', $APP, '--instexe', "$APP\app.exe", '--beacon', "$RUN\$tag-beacon.json")
  $out = & "$B\wp4_harness.exe" @a 2>&1
  $code = $LASTEXITCODE
  $out | Out-File -Encoding utf8 $log
  Write-Output "== $tag (exit=$code) =="
  Write-Output $out
}

function Expect-Beacon([string]$tag) {
  $f = "$RUN\$tag-beacon.json"
  $deadline = (Get-Date).AddSeconds(20)
  while ((Get-Date) -lt $deadline -and -not (Test-Path $f)) { Start-Sleep -Milliseconds 500 }
  if (Test-Path $f) { Write-Output ("beacon: " + (Get-Content $f -Raw).Trim()) }
  else { Write-Output 'beacon: MISSING' }
}

$tag = $args[0]
Write-Output ("SCENARIO=" + $tag + " TIME=" + (Get-Date -Format 'o'))
switch ($tag) {
  'S1' {
    Clean-App $true
    Start-Resident
    Run-Harness 'S1' 'manifest-good.sig' 'S1-state.json'
    Expect-Beacon 'S1'
    Write-Output ('installed FileVersion=' + (Get-Item "$APP\app.exe").VersionInfo.FileVersion)
    Show-Installs
    Write-Output 'install.log:'; Get-Content "$APP\install.log" -ErrorAction SilentlyContinue
    Get-Content "$RUN\resident.json" -ErrorAction SilentlyContinue | Write-Output
  }
  'S2' {
    Run-Harness 'S2' 'manifest-good.sig' 'S2-state.json'
    Expect-Beacon 'S2'
  }
  'S3' {
    Clean-App $false
    Run-Harness 'S3' 'manifest-half.sig' 'S3-state.json'
    Expect-Beacon 'S3'
    Write-Output '--- S3 retry with manifest-retry (same state) ---'
    Run-Harness 'S3r' 'manifest-retry.sig' 'S3-state.json'
    Expect-Beacon 'S3r'
    Write-Output ('installed FileVersion=' + (Get-Item "$APP\app.exe" -ErrorAction SilentlyContinue).VersionInfo.FileVersion)
  }
  'S4' {
    Clean-App $true
    Run-Harness 'S4' 'manifest-oldver.sig' 'S4-state.json'
    Expect-Beacon 'S4'
    Write-Output ('installed FileVersion=' + (Get-Item "$APP\app.exe").VersionInfo.FileVersion)
  }
  'S5' {
    Clean-App $true
    Run-Harness 'S5' 'manifest-maczip.sig' 'S5-state.json'
    Expect-Beacon 'S5'
    Write-Output ('installed FileVersion=' + (Get-Item "$APP\app.exe").VersionInfo.FileVersion)
  }
}
Write-Output 'SCENARIO_DONE'
