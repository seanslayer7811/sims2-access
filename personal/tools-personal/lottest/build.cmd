@echo off
setlocal
set CORE=%~1
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvarsall.bat`) do set VCVARS="%%v"
call %VCVARS% x86 >nul 2>&1 || exit /b 1
cd /d "%~dp0"
cl /nologo /std:c++17 /O2 /EHsc /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I"%CORE%" test.cpp "%CORE%\game\lotfiles.cpp" /Fe:lottest.exe /link shell32.lib || exit /b 1
lottest.exe
