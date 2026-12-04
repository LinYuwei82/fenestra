; Fenestra Windows installer (fenestra#20 release-chain artifact).
; Conventions match the #17 WP4 real-machine verified package: silent /S, per-user
; install dir, HKCU Uninstall registry (DisplayVersion/InstallLocation as the
; installed_path lookup contract), FileVersion aligned with -DVERSION.
; Invoke:
;   makensis -DVERSION=x.y.z -DSTAGE_DIR=<cmake --install prefix> -DOUT_FILE=<name> fenestra.nsi
; Note: keep this script ASCII-only; this NSIS build rejects non-ASCII text files.
Unicode true

!ifndef VERSION
  !error "fenestra.nsi: -DVERSION=<major.minor.patch> is required"
!endif
!ifndef STAGE_DIR
  !define STAGE_DIR "stage"
!endif

Name "Fenestra"
!ifdef OUT_FILE
  OutFile "${OUT_FILE}"
!else
  OutFile "Fenestra-${VERSION}-windows-x64.exe"
!endif
InstallDir "$LOCALAPPDATA\Programs\Fenestra"
InstallDirRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "InstallLocation"
SilentInstall silent
RequestExecutionLevel user

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=1033 "ProductName" "Fenestra"
VIAddVersionKey /LANG=1033 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "FileDescription" "Fenestra Windows installer"
VIAddVersionKey /LANG=1033 "LegalCopyright" "MIT License"

Section "Install"
  SetOutPath "$INSTDIR"
  File /r "${STAGE_DIR}\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "DisplayName" "Fenestra"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "Publisher" "Fenestra"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra" "UninstallString" '"$INSTDIR\uninstall.exe"'
SectionEnd

Section "Uninstall"
  RMDir /r "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fenestra"
SectionEnd
