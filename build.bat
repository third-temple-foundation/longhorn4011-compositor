@echo off
rem build.bat - Longhorn 4011 Phase 4 & 5 Full Authentic Plex Desktop Shell.
rem Run from Windows PowerShell 5.1 with:  .\build.bat
rem Auto-detects MSVC (cl.exe) or MinGW (gcc.exe).
rem d3d9.dll, dwmapi.dll, winmm.dll, and wininet.dll are loaded dynamically via LoadLibraryA.
setlocal
cd /d "%~dp0"
if not exist bin mkdir bin

set COMP_SRC=main.c compositor.c plex_chrome.c text_gdi.c win_capture.c sidebar.c start_menu.c lh_media.c lh_settings.c desktop_icons.c tray_info.c logoff_dialog.c winfs_search.c ipc.c d3d9_backend.c gdi_backend.c

where cl >nul 2>nul
if %ERRORLEVEL%==0 goto msvc

where gcc >nul 2>nul
if %ERRORLEVEL%==0 goto mingw

echo Neither cl.exe nor gcc.exe is on PATH.
echo   MSVC : open "x64 Native Tools Command Prompt" / run vcvars64.bat first.
echo   MinGW: add the MinGW-w64 bin folder to PATH.
exit /b 1

:msvc
echo [build] MSVC cl.exe
cl /nologo /O2 /W4 /std:c11 /D_CRT_SECURE_NO_WARNINGS %COMP_SRC% /Fe:bin\lh_compositor.exe /Fo:bin\ /link user32.lib gdi32.lib kernel32.lib shell32.lib advapi32.lib
if errorlevel 1 goto fail
cl /nologo /O2 /W4 /std:c11 /D_CRT_SECURE_NO_WARNINGS lh_sidebardata.c /Fe:bin\lh_sidebardata.exe /Fo:bin\ /link user32.lib kernel32.lib
if errorlevel 1 goto fail
cl /nologo /O2 /W4 /std:c11 /D_CRT_SECURE_NO_WARNINGS client_demo.c /Fe:bin\lh_client.exe /Fo:bin\ /link user32.lib kernel32.lib
if errorlevel 1 goto fail
goto sizes

:mingw
echo [build] MinGW gcc.exe
gcc -std=c99 -O2 -Wall -Wextra -mwindows %COMP_SRC% -o bin\lh_compositor.exe -luser32 -lgdi32 -lkernel32 -lshell32 -ladvapi32 -lm
if errorlevel 1 goto fail
gcc -std=c99 -O2 -Wall -Wextra -mwindows lh_sidebardata.c -o bin\lh_sidebardata.exe -luser32 -lkernel32
if errorlevel 1 goto fail
gcc -std=c99 -O2 -Wall -Wextra client_demo.c -o bin\lh_client.exe -lkernel32
if errorlevel 1 goto fail
goto sizes

:sizes
echo.
echo [build] OK
for %%F in (bin\lh_compositor.exe bin\lh_sidebardata.exe bin\lh_client.exe) do echo   %%F  %%~zF bytes
exit /b 0

:fail
echo [build] FAILED
exit /b 1
