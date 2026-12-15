@echo off
setlocal
REM ========================================================================
REM build_portable.bat - Build portable distribution of briefutil
REM ========================================================================
REM
REM Creates a self-contained portable directory under dist/ with a visible
REM briefutil.exe GUI launcher, a briefutil_cli.bat CLI launcher, and a
REM briefutil_runtime\ directory containing the real binaries and all Qt/MinGW
REM runtime dependencies.
REM
REM Requires a build_config.bat file with local tool paths.
REM See build_config.bat.example for a template.
REM
REM ========================================================================

cd /d %~dp0

REM -- Load local build configuration --
if not exist "%~dp0build_config.bat" (
    echo ERROR: build_config.bat not found.
    echo.
    echo Copy build_config.bat.example to build_config.bat and set the paths
    echo for your local Qt / MinGW installation.  For example:
    echo.
    echo   set QT_PREFIX=C:\Qt\6.10.1\mingw_64
    echo   set MINGW_BIN=C:\Qt\Tools\mingw1310_64\bin
    echo   set CMAKE=C:\Qt\Tools\CMake_64\bin\cmake.exe
    echo   set NINJA=C:\Qt\Tools\Ninja\ninja.exe
    echo.
    exit /b 1
)
call "%~dp0build_config.bat"

set BUILD_DIR=%~dp0build_portable
set DIST_DIR=%~dp0dist

REM -- Verify prerequisites --
if not exist "%CMAKE%" (
    echo ERROR: CMake not found at %CMAKE%
    exit /b 1
)
if not exist "%MINGW_BIN%\g++.exe" (
    echo ERROR: MinGW g++ not found at %MINGW_BIN%\g++.exe
    exit /b 1
)
if not exist "%QT_PREFIX%\bin\qmake.exe" (
    echo ERROR: Qt kit not found at %QT_PREFIX%
    exit /b 1
)

REM -- Configure --
echo.
echo [1/5] Configuring CMake ...
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

"%CMAKE%" -G Ninja ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_PREFIX_PATH="%QT_PREFIX%" ^
    -DCMAKE_CXX_COMPILER="%MINGW_BIN%\g++.exe" ^
    -DCMAKE_C_COMPILER="%MINGW_BIN%\gcc.exe" ^
    -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
    -S "%~dp0briefutil" ^
    -B "%BUILD_DIR%"
if errorlevel 1 (
    echo ERROR: CMake configuration failed.
    exit /b 1
)

REM -- Build --
echo.
echo [2/5] Building ...
"%CMAKE%" --build "%BUILD_DIR%" --config Release -j8
if errorlevel 1 (
    echo ERROR: Build failed.
    exit /b 1
)

REM -- Assemble portable directory --
echo.
echo [3/5] Assembling portable distribution ...

set PORTABLE_DIR=%DIST_DIR%\portable
set RUNTIME_DIR=%PORTABLE_DIR%\briefutil_runtime
if exist "%PORTABLE_DIR%" rmdir /s /q "%PORTABLE_DIR%"
if exist "%PORTABLE_DIR%" (
    echo ERROR: Failed to clear the previous portable directory.
    exit /b 1
)

REM Share the installed runtime and license files with the Windows installer.
REM The portable launchers expect bin under the name briefutil_runtime.
"%CMAKE%" --install "%BUILD_DIR%" --config Release --prefix "%PORTABLE_DIR%"
if errorlevel 1 exit /b 1
"%CMAKE%" -E rename "%PORTABLE_DIR%\bin" "%RUNTIME_DIR%"
if errorlevel 1 exit /b 1
for %%F in (
    briefutil.exe
    briefutil_cli.exe
    platforms\qwindows.dll
    qml\QtQuick\Controls\Basic\qmldir
    qml\QtQuick\Dialogs\qmldir
    fonts\DejaVuSans.ttf
) do (
    if not exist "%RUNTIME_DIR%\%%F" (
        echo ERROR: Missing portable dependency %%F
        exit /b 1
    )
)
copy /y "%BUILD_DIR%\app\briefutil_portable_launcher.exe" "%PORTABLE_DIR%\briefutil.exe" >nul
if errorlevel 1 exit /b 1

(
    echo @echo off
    echo setlocal
    echo set "BRIEFUTIL_PORTABLE_ROOT=%%~dp0"
    echo "%%~dp0briefutil_runtime\briefutil_cli.exe" %%*
) > "%PORTABLE_DIR%\briefutil_cli.bat"
if errorlevel 1 exit /b 1

REM -- Build info --
echo.
echo [4/5] Writing build info ...

for /f %%i in ('git rev-parse --short HEAD 2^>nul') do set GIT_COMMIT=%%i
for /f %%i in ('git rev-parse --abbrev-ref HEAD 2^>nul') do set GIT_BRANCH=%%i
for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format yyyy-MM-dd_HH:mm"') do set TIMESTAMP=%%i

(
    echo Build timestamp: %TIMESTAMP%
    echo Git branch:      %GIT_BRANCH%
    echo Git commit:      %GIT_COMMIT%
    echo Configuration:   Release
    echo Toolchain:       MinGW ^(GCC^)
    echo Qt:              %QT_PREFIX%
) > "%RUNTIME_DIR%\briefutil_build_info.txt"

REM -- Create ZIP archive --
echo.
echo [5/5] Creating ZIP archive ...

for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format yyyy_MMM_dd_HHmm"') do set STAMP=%%i
set ZIP_NAME=briefutil_%STAMP%_w64.zip
set ZIP_PATH=%DIST_DIR%\%ZIP_NAME%
if exist "%ZIP_PATH%" del /q "%ZIP_PATH%"

powershell -NoProfile -Command "Compress-Archive -Path (Join-Path $env:PORTABLE_DIR '*') -DestinationPath $env:ZIP_PATH -Force -ErrorAction Stop"
if errorlevel 1 (
    echo ERROR: ZIP creation failed. Portable directory is still available.
    exit /b 1
) else (
    echo Created: %ZIP_PATH%
)

echo.
echo ========================================================================
echo Portable distribution ready at:
echo   %PORTABLE_DIR%
echo   %ZIP_PATH%
echo ========================================================================
