@echo off
rem Builds build\installer\LicenseManagerTool-Setup-<version>.exe (Inno Setup, per-user, Node.js bundled).
rem   build-installer.bat           builds x64-Release first
rem   build-installer.bat nobuild   uses the existing build\Release
rem Optional environment: QT_BIN (Qt bin folder with windeployqt.exe), ISCC (path of ISCC.exe).
setlocal EnableExtensions
set "ROOT=%~dp0.."
pushd "%ROOT%" || exit /b 1
set "ROOT=%CD%"
set "STAGE=%ROOT%\build\installer\stage"
set "NODE_ZIP=%ROOT%\build\installer-cache\node-v24.24.0-win-x64.zip"
set "NODE_SHA=97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc"
if not defined QT_BIN set "QT_BIN=C:\Qt\5.15.2\msvc2019_64\bin"
if not defined ISCC set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"

if /i not "%~1"=="nobuild" (
  call "%ROOT%\build.bat" x64-Release || goto :fail
)
if not exist "%ROOT%\build\Release\LicenseManagerTool.exe" (echo Missing build\Release\LicenseManagerTool.exe & goto :fail)
if not exist "%QT_BIN%\windeployqt.exe" (echo windeployqt.exe not found in "%QT_BIN%" ^(set QT_BIN^) & goto :fail)
if not exist "%ISCC%" (echo ISCC.exe not found: "%ISCC%" ^(install Inno Setup 6 or set ISCC^) & goto :fail)
if not defined QT_LICENSE set "QT_LICENSE=%QT_BIN%\..\..\..\Licenses\LICENSE"
if not exist "%QT_LICENSE%" (echo Qt license file not found: "%QT_LICENSE%" ^(set QT_LICENSE^) & goto :fail)

rem version from CMakeLists.txt: set(LIBRARY_VERSION "x.y.z")
set "VERSION="
for /f tokens^=2^ delims^=^" %%v in ('findstr /b /c:"set(LIBRARY_VERSION" "%ROOT%\CMakeLists.txt"') do if not defined VERSION set "VERSION=%%v"
if not defined VERSION (echo Could not read LIBRARY_VERSION & goto :fail)

rem Node.js: verify the archive before use
if not exist "%NODE_ZIP%" (echo Missing "%NODE_ZIP%" & goto :fail)
for /f %%h in ('powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%NODE_ZIP%').Hash.ToLower()"') do set "GOT=%%h"
if /i not "%GOT%"=="%NODE_SHA%" (echo SHA-256 of the Node.js archive does not match & goto :fail)

if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%STAGE%" || goto :fail

copy /y "%ROOT%\build\Release\LicenseManagerTool.exe" "%STAGE%\" >nul || goto :fail
"%QT_BIN%\windeployqt.exe" --release --no-translations --no-compiler-runtime --no-system-d3d-compiler --no-opengl-sw --dir "%STAGE%" "%STAGE%\LicenseManagerTool.exe" || goto :fail

rem MSVC runtime, app-local (newest redist of the Visual Studio found by vswhere)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio not found by vswhere & goto :fail)
powershell -NoProfile -Command "$d = Get-ChildItem -Directory -Path '%VSDIR%\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT' | Sort-Object { [version](($_.FullName -split '\\MSVC\\')[1] -split '\\')[0] } | Select-Object -Last 1; if (-not $d) { exit 1 }; 'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll' | ForEach-Object { Copy-Item -LiteralPath (Join-Path $d.FullName $_) -Destination '%STAGE%' -ErrorAction Stop }" || (echo MSVC runtime DLLs not found & goto :fail)

rem Node.js, only what npm ci needs
set "NTMP=%ROOT%\build\installer\node-unzip"
if exist "%NTMP%" rmdir /s /q "%NTMP%"
mkdir "%NTMP%" && "%SystemRoot%\System32\tar.exe" -xf "%NODE_ZIP%" -C "%NTMP%" || goto :fail
for /d %%d in ("%NTMP%\node-v*") do set "NSRC=%%d"
mkdir "%STAGE%\node" || goto :fail
for %%f in (node.exe npm npm.cmd npx npx.cmd LICENSE) do copy /y "%NSRC%\%%f" "%STAGE%\node\" >nul || goto :fail
xcopy /e /i /q /y "%NSRC%\node_modules" "%STAGE%\node\node_modules" >nul || goto :fail
rmdir /s /q "%NTMP%"

copy /y "%ROOT%\LICENSE" "%STAGE%\LICENSE.txt" >nul || goto :fail
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\installer\make-notices.ps1" -Out "%STAGE%\THIRD-PARTY-NOTICES.txt" -QtLicense "%QT_LICENSE%" -OpenSslLicense "%ROOT%\installer\licenses\OpenSSL-3.5.10-LICENSE.txt" -NodeVersion "24.24.0" || goto :fail

"%ISCC%" /Qp "/DAppVersion=%VERSION%" "%ROOT%\installer\LicenseManagerTool.iss" || goto :fail
echo.
echo Built build\installer\LicenseManagerTool-Setup-%VERSION%.exe
popd
exit /b 0
:fail
echo Installer build FAILED.
popd
exit /b 1
