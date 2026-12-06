@echo off
D:\fns22old\wp22\build\Release\wp22_main.exe race > D:\fns22old\wp22\out-race.log 2>&1
echo APP-RC=%errorlevel%>> D:\fns22old\wp22\out-race.log
