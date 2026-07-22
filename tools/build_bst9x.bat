@echo off
rem Build tools\test_bst9x.c as a Windows 95/98-compatible console exe.
rem
rem The PE patch at the end is essential: modern link.exe stamps subsystem 6.0
rem and the 9x loader refuses to start such an image at all, so an unpatched
rem test exe fails with "This program cannot be run in MS-DOS mode" or nothing.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSPATH=%%i"
call "%VSPATH%\VC\Auxiliary\Build\vcvars32.bat" >nul
if not exist "%~dp0..\build" mkdir "%~dp0..\build"
pushd "%~dp0..\build"

cl /nologo /c /W3 /O1 /GS- /DWIN32 /D_WIN32_WINNT=0x0400 /DWINVER=0x0400 ..\tools\test_bst9x.c
if errorlevel 1 ( echo COMPILE FAILED & popd & exit /b 1 )

link /nologo /NODEFAULTLIB /ENTRY:WinMainCRTStartup /SUBSYSTEM:CONSOLE,4.0 /MACHINE:X86 ^
 /OUT:test_bst9x.exe test_bst9x.obj kernel32.lib user32.lib
if errorlevel 1 ( echo LINK FAILED & popd & exit /b 1 )

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patch_pe.ps1" -Path "%CD%\test_bst9x.exe" -Major 4 -Minor 0
if errorlevel 1 ( echo PE PATCH FAILED & popd & exit /b 1 )

echo.
echo BUILD OK -^> %CD%\test_bst9x.exe
echo Copy it next to b32_tts.dll on the 9x machine and run it; it writes bst9x.log.
popd
endlocal
