@echo off
rem Builds spotify-radio.dll (the mod, for VODKA's mods folder) and preview.exe (the station outside the game) with MSVC x64.
rem   build.bat [out folder, default .\out]
setlocal
set OUT=%~1
if "%OUT%"=="" set OUT=%~dp0out
if not exist "%OUT%" mkdir "%OUT%"
if not defined VSCMD_ARG_TGT_ARCH call "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
set CF=/nologo /O2 /W3 /MT /EHsc /std:c++20 /DWZSPOT_STATIC /D_CRT_SECURE_NO_WARNINGS
set LIBS=avrt.lib windowscodecs.lib ole32.lib oleaut32.lib mmdevapi.lib windowsapp.lib user32.lib shell32.lib
set SRC=src\wzspot.cpp src\rattle.cpp src\eq.cpp src\radio.cpp src\log.cpp
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
cl %CF% /Fo"%OUT%\obj\\" /LD %SRC% src\hooks.cpp src\icon.cpp src\dllmain.cpp /Fe"%OUT%\spotify-radio.dll" /link %LIBS% || exit /b 1
cl %CF% /Fo"%OUT%\obj\\" %SRC% tools\preview.cpp /Fe"%OUT%\preview.exe" /link %LIBS% || exit /b 1
cl %CF% /Fo"%OUT%\obj\\" src\wzspot.cpp src\log.cpp tools\record.cpp /Fe"%OUT%\record.exe" /link %LIBS% || exit /b 1
copy /y assets\rattle_long.wav "%OUT%\" >nul
echo spotify-radio built in %OUT%
