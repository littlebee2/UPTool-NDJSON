@echo off
chcp 65001 >nul
setlocal
rem Qt/MinGW 已从 E: 迁到 D:，如换机器请改这两行
set QT=D:\QT\Qt5.14.2\5.14.2\mingw73_64
set MINGW=D:\QT\Qt5.14.2\Tools\mingw730_64\bin
set PATH=%QT%\bin;%MINGW%;%PATH%

cd /d "%~dp0"

echo [1/3] CMake configure (Ninja)...
cmake -S . -B build -G Ninja ^
  -DCMAKE_MAKE_PROGRAM=ninja ^
  -DCMAKE_CXX_COMPILER=%MINGW%\g++.exe ^
  -DCMAKE_PREFIX_PATH=%QT%
if errorlevel 1 goto :fail

echo [2/3] Build...
cmake --build build
if errorlevel 1 goto :fail

echo [3/3] Deploy Qt runtime ...
windeployqt --no-translations --no-compiler-runtime build\uart1_json_qt.exe
copy /Y "%QT%\bin\Qt5Core.dll" "%QT%\bin\Qt5Gui.dll" "%QT%\bin\Qt5Widgets.dll" "%QT%\bin\Qt5SerialPort.dll" "%QT%\bin\Qt5Svg.dll" build\ >nul
copy /Y "%MINGW%\libgcc_s_seh-1.dll" "%MINGW%\libstdc++-6.dll" "%MINGW%\libwinpthread-1.dll" build\ >nul
copy /Y "%QT%\plugins\platforms\qoffscreen.dll" build\platforms\ >nul
echo.
echo DONE: build\uart1_json_qt.exe
exit /b 0

:fail
echo BUILD FAILED
exit /b 1
