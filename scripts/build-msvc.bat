@echo off
rem Configures, builds and tests one MSVC preset from a plain command prompt or PowerShell:
rem     scripts\build-msvc.bat [preset] [target]
rem preset: msvc-debug (default), msvc-release or msvc-asan; target: a build target, default all.
rem It finds Visual Studio (2022 or newer) with vswhere and loads its x64 environment (cl, CMake, Ninja), which a
rem Developer Command Prompt would already have.
setlocal

set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=msvc-debug"
set "TARGET=%~2"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo error: vswhere.exe not found: install Visual Studio 2022 or newer with "Desktop development with C++"
    exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
if not exist "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" (
    echo error: vcvars64.bat not found under "%VSROOT%"
    exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

cd /d "%~dp0.."
cmake --preset %PRESET% || exit /b 1
if "%TARGET%"=="" (
    cmake --build --preset %PRESET% || exit /b 1
) else (
    cmake --build --preset %PRESET% --target %TARGET% || exit /b 1
)
ctest --preset %PRESET% || exit /b 1
endlocal
