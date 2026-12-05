; WP4 段③：半装包——rc=0 但 app.exe 不落地（M-B 存在性必红）。
!define VER "0.3.5"
OutFile "wp4-half-0.3.5-win.exe"
InstallDir "D:\wp4\app"
SilentInstall silent
RequestExecutionLevel user

Section "Install"
  CreateDirectory "$INSTDIR"
  FileOpen $0 "$INSTDIR\install.log" a
  FileWrite $0 "wp4 HALF install v=${VER} start inst=$INSTDIR$\r$\n"
  SetOutPath "$INSTDIR"
  File /oname=README-half.txt "half-readme.txt"
  FileWrite $0 "payload app.exe NOT copied (simulated mid-install abort, rc=0)$\r$\n"
  FileClose $0
SectionEnd
