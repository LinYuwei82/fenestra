@echo off
rem fns18 repro driver (console session, High IL via schtasks)
set ROOT=D:\fns18
del %ROOT%\go7.flag 2>nul
del %ROOT%\xprobe7.log 2>nul
del %ROOT%\out-run7.log 2>nul
start "" /b %ROOT%\build\Debug\fns18_repro.exe noclose+race > %ROOT%\out-run7.log 2>&1

rem wait for WAITFILE marker (max 120s)
set /a N=0
:waitloop
findstr /C:"WAITFILE begin" %ROOT%\out-run7.log >nul 2>&1
if %errorlevel%==0 goto doxprobe
set /a N+=1
if %N% geq 240 goto timeout
ping -n 2 127.0.0.1 >nul
goto waitloop

:doxprobe
powershell -NoProfile -ExecutionPolicy Bypass -File %ROOT%\xprobe.ps1 > %ROOT%\xprobe7.log 2>&1
echo done> %ROOT%\go7.flag
goto waitexit

:timeout
echo TIMEOUT7> %ROOT%\go7.flag

:waitexit
set /a N=0
:exitloop
tasklist /FI "IMAGENAME eq fns18_repro.exe" /NH | findstr /I fns18_repro.exe >nul 2>&1
if %errorlevel%==0 (
  set /a N+=1
  if %N% geq 120 goto killit
  ping -n 2 127.0.0.1 >nul
  goto exitloop
)
goto end
:killit
taskkill /F /IM fns18_repro.exe >nul 2>&1
:end
echo DONE7>> %ROOT%\out-run7.log
