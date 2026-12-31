@echo off
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul || set "PATH=C:\msys64\ucrt64\bin;%PATH%"
where g++ >nul 2>nul || (echo g++ not found. Install MSYS2 with the ucrt64 gcc package. & exit /b 1)
if not exist build mkdir build
if exist build\open-agent-call.exe start "" /wait build\open-agent-call.exe --quit
ping -n 2 127.0.0.1 >nul
windres src\app.rc -O coff -o build\app.o || exit /b 1
g++ -std=c++17 -Os -s -Wall -Wextra -municode -mwindows -static -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wl,--gc-sections src\main.cpp build\app.o -o build\open-agent-call.exe -lole32 -loleaut32 -luuid -luiautomationcore -ldwmapi -lgdi32 -lshell32 || exit /b 1
echo Built build\open-agent-call.exe
