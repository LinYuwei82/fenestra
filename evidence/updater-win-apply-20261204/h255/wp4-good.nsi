; WP4 段①：真实全装包——原位覆盖（rename 手法）＋注册表 Uninstall 记录＋自写安装日志。
!define VER "0.3.2"
OutFile "wp4-app-0.3.2-win.exe"
InstallDir "D:\wp4\app"
SilentInstall silent
RequestExecutionLevel user
!include LogicLib.nsh

Section "Install"
  CreateDirectory "$INSTDIR"
  FileOpen $0 "$INSTDIR\install.log" a
  FileWrite $0 "wp4 install v=${VER} start inst=$INSTDIR$\r$\n"
  SetOutPath "$INSTDIR"
  File "app_new.exe"
  ${If} ${FileExists} "$INSTDIR\app.exe"
    Delete "$INSTDIR\app.exe.old"
    Rename "$INSTDIR\app.exe" "$INSTDIR\app.exe.old"
    FileWrite $0 "renamed live app.exe -> app.exe.old$\r$\n"
  ${EndIf}
  Delete "$INSTDIR\app.exe"
  Rename "$INSTDIR\app_new.exe" "$INSTDIR\app.exe"
  FileWrite $0 "installed app.exe (from app_new.exe)$\r$\n"
  Delete "$INSTDIR\app.exe.old"
  FileWrite $0 "removed app.exe.old$\r$\n"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\wp4-app" "DisplayName" "WP4 App"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\wp4-app" "DisplayVersion" "${VER}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\wp4-app" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\wp4-app" "Publisher" "fens-wp4"
  FileWrite $0 "registry Uninstall entry written DisplayVersion=${VER}$\r$\n"
  FileWrite $0 "wp4 install v=${VER} done$\r$\n"
  FileClose $0
SectionEnd
