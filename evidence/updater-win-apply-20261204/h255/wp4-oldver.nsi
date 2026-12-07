; WP4 段③变体：装成旧版本载荷（0.3.1）——M-E 版本比对必红。
!define VER "0.3.6"
OutFile "wp4-oldver-0.3.6-win.exe"
InstallDir "D:\wp4\app"
SilentInstall silent
RequestExecutionLevel user

Section "Install"
  CreateDirectory "$INSTDIR"
  FileOpen $0 "$INSTDIR\install.log" a
  FileWrite $0 "wp4 OLDVER install v=${VER} start inst=$INSTDIR$\r$\n"
  SetOutPath "$INSTDIR"
  File "app_old.exe"
  Delete "$INSTDIR\app.exe"
  Rename "$INSTDIR\app_old.exe" "$INSTDIR\app.exe"
  FileWrite $0 "installed app.exe from app_old.exe (FileVersion stays 0.3.1)$\r$\n"
  FileClose $0
SectionEnd
