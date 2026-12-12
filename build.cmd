@echo off
rem Builds bin\TransparentTaskbar.exe and bin\TransparentTaskbarTAP.dll (x64). Needs Visual Studio Build Tools with the C++ workload.
setlocal
cd /d "%~dp0"
set "VSDIR="
rem pushd so the "(x86)" path never sits inside for's parentheses.
pushd "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer" 2>nul && (
  for /f "usebackq delims=" %%i in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
  popd
)
if not defined VSDIR echo Visual Studio C++ build tools not found.& exit /b 1
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
if not exist bin mkdir bin
rem /MT: explorer.exe loads the DLL, so it must not depend on the VC++ runtime being installed.
set FLAGS=/nologo /DUNICODE /D_UNICODE /std:c++17 /EHsc /O2 /MT /W4 /permissive- /Fobin\
cl %FLAGS% app.cpp /Febin\TransparentTaskbar.exe /link /SUBSYSTEM:WINDOWS user32.lib shell32.lib ole32.lib advapi32.lib || exit /b 1
cl %FLAGS% /LD tap.cpp /Febin\TransparentTaskbarTAP.dll /link windowsapp.lib oleaut32.lib || (
  echo Explorer keeps the DLL loaded once the app has run. Restart Explorer, or sign out and in, then build again.
  exit /b 1
)
echo Built bin\TransparentTaskbar.exe and bin\TransparentTaskbarTAP.dll
