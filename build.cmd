@echo off
rem ---------------------------------------------------------------------------
rem  GraphicsTabletDriver - one-shot CMake build
rem
rem  Picks a toolchain automatically:
rem    1. g++ (MinGW-w64)            - preferred
rem    2. clang-cl (LLVM + MSVC SDK) - used when MinGW is absent
rem    3. MSVC cl.exe
rem
rem  Override with:  set GTD_GENERATOR=...  and  set GTD_CXX=...
rem  Both CMake and the chosen compiler must be on PATH.
rem ---------------------------------------------------------------------------
setlocal enabledelayedexpansion
cd /d "%~dp0"

where cmake >nul 2>&1
if errorlevel 1 (
    echo [build] CMake not found on PATH. Install it or add it to PATH.
    exit /b 1
)
set "CMAKE=cmake"

set "BUILD_DIR=build"
set "GEN=%GTD_GENERATOR%"
set "EXTRA="

if not defined GEN (
    where g++ >nul 2>&1
    if not errorlevel 1 (
        where mingw32-make >nul 2>&1
        if not errorlevel 1 (
            set "GEN=MinGW Makefiles"
            echo [build] toolchain: g++ ^(MinGW-w64^)
        )
    )
)

if not defined GEN (
    rem Locate Visual Studio through vswhere, which is installed with every
    rem VS 2017+ (including the Build Tools).
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    set "VSROOT="
    if exist "!VSWHERE!" (
        for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
    )
    if defined VSROOT if exist "!VSROOT!\VC\Auxiliary\Build\vcvars64.bat" (
        call "!VSROOT!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
        where clang-cl >nul 2>&1
        if not errorlevel 1 (
            set "GEN=NMake Makefiles"
            set "EXTRA=-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl"
            echo [build] toolchain: clang-cl ^(LLVM^)
        ) else (
            set "GEN=NMake Makefiles"
            echo [build] toolchain: MSVC cl.exe
        )
    )
)

if not defined GEN (
    echo [build] No C++ toolchain found ^(need g++/MinGW, clang-cl or MSVC^).
    exit /b 1
)

if not "%GTD_CXX%"=="" set "EXTRA=%EXTRA% -DCMAKE_CXX_COMPILER=%GTD_CXX%"

echo [build] configuring ^(%GEN%^)...
"%CMAKE%" -S . -B "%BUILD_DIR%" -G "%GEN%" %EXTRA% -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
    echo.
    echo [build] configure FAILED.
    exit /b 1
)

echo [build] building...
"%CMAKE%" --build "%BUILD_DIR%" --config Release
if errorlevel 1 (
    echo.
    echo [build] build FAILED.
    exit /b 1
)

echo.
if exist "bin\gtd.exe" (
    echo [build] OK -^> %cd%\bin\gtd.exe
) else (
    echo [build] built, but bin\gtd.exe was not produced.
    exit /b 1
)
exit /b 0
