@echo off
rem Builds only the x86 core (Sims2Access.dll) of the Sims 2 accessibility mod from the v0.4.0
rem source with the personal changes (upstream-v0.4.0\sims2-0.4.0), as mod\build.bat does, without
rem SpeechHost/Prism or the manual (pandoc). Output: upstream-v0.4.0\sims2-0.4.0\mod\out\.
setlocal
set ROOT=%~dp0upstream-v0.4.0\sims2-0.4.0\mod\
set OUT=%ROOT%out
set MH=%ROOT%third_party\minhook
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvarsall.bat`) do set VCVARS="%%v"
set CXXFLAGS=/nologo /std:c++17 /O2 /W3 /MT /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN
for %%d in ("%OUT%" "%OUT%\obj32" "%OUT%\objmh") do if not exist %%d mkdir %%d
call %VCVARS% x86 >nul 2>&1 || exit /b 1
cl /nologo /c /O2 /MT /W3 /I"%MH%\include" /Fo"%OUT%\objmh\\" ^
   "%MH%\src\buffer.c" "%MH%\src\hook.c" "%MH%\src\trampoline.c" "%MH%\src\hde\hde32.c" || exit /b 1
lib /nologo /out:"%OUT%\objmh\minhook.lib" "%OUT%\objmh\*.obj" || exit /b 1
set CORE=%ROOT%core
cl %CXXFLAGS% /Zi /EHa /LD /I"%MH%\include" /Fo"%OUT%\obj32\\" /Fd"%OUT%\obj32\core.pdb" ^
   "%CORE%\main.cpp" "%CORE%\util\*.cpp" "%CORE%\lang\*.cpp" "%CORE%\speech\*.cpp" "%CORE%\input\*.cpp" ^
   "%CORE%\game\*.cpp" "%CORE%\nav\*.cpp" /Fe"%OUT%\Sims2Access.dll" ^
   /link /DEBUG /MAP:"%OUT%\Sims2Access.map" /PDB:"%OUT%\Sims2Access.pdb" "%OUT%\objmh\minhook.lib" user32.lib advapi32.lib shell32.lib || exit /b 1
echo built %OUT%\Sims2Access.dll
