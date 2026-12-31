@echo off
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul || set "PATH=C:\msys64\ucrt64\bin;%PATH%"
if not exist build mkdir build
g++ -std=c++17 -O1 -Wall -Wextra -Wno-unused-function -static tests\tests.cpp -o build\tests.exe -lole32 -loleaut32 -luuid -luiautomationcore -ldwmapi -lgdi32 -lshell32 || exit /b 1
build\tests.exe
