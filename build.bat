@echo off
setlocal enabledelayedexpansion

rem Portable build script: builds from the folder this script lives in.
rem Requires CMake and MinGW-w64 (gcc/g++/mingw32-make) on PATH, or edit the
rem two PATH entries below to match your install.
set "PATH=C:\msys64\mingw64\bin;C:\Program Files\CMake\bin;%PATH%"
set "SRC=%~dp0"
if "%SRC:~-1%"=="\" set "SRC=%SRC:~0,-1%"
set "BLD=%SRC%\build"

echo === Configuring with CMake ===
cmake -S "%SRC%" -B "%BLD%" -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_MAKE_PROGRAM=mingw32-make -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
    echo CMake configuration FAILED
    exit /b 1
)

echo.
echo === Building ===
cmake --build "%BLD%" --config Release -- -j4
if errorlevel 1 (
    echo Build FAILED
    exit /b 1
)

echo.
echo === Build SUCCEEDED ===
dir /b /s "%BLD%\bin\*.exe" 2>nul
exit /b 0
