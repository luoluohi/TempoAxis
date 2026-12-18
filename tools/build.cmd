@echo off
setlocal EnableExtensions
cd /d "%~dp0.."
if not defined QTDIR set "QTDIR=%CD%\.work\Qt\5.15.2\msvc2019_64"
if not exist "%QTDIR%\bin\moc.exe" (
  echo Set QTDIR to a Qt 5.15.2 MSVC 2019 x64 SDK with qtbase.
  exit /b 2
)
if not defined VSCMD_VER for /f "tokens=*" %%I in ('"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "VSDIR=%%I"
if not defined VSCMD_VER call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo
if errorlevel 1 exit /b 2
set "PATH=%QTDIR%\bin;%PATH%"
cmake -S . -B .work\build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%QTDIR%" || exit /b 2
if not defined CMAKE_BUILD_PARALLEL_LEVEL set "CMAKE_BUILD_PARALLEL_LEVEL=4"
cmake --build .work\build || exit /b 3
ctest --test-dir .work\build -C Release --output-on-failure || exit /b 4
cmake --install .work\build --prefix ".work\stage"
exit /b %errorlevel%
