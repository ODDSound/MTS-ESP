@echo off
setlocal enableextensions

rem Signs the LIBMTS.dll builds, then compiles MtsEspLibrary_x86_x64.iss and
rem code-signs the resulting installer, using signtool.exe pinned to a
rem specific certificate (/sha1) rather than /a's "best guess" auto-select.
rem
rem The signtool path, certificate thumbprint and any extra signtool args
rem (timestamp server, hash algorithms, etc.) can differ per build machine,
rem so they live in sign-config.bat (gitignored, not committed) rather than
rem here - see sign-config.bat.example to set one up.
rem
rem The [Setup] section only references a sign tool named "hsm" when the SIGN
rem preprocessor variable is defined (passed below via ISCC's /D switch); its
rem actual command is supplied here via ISCC's /S switch rather than relying
rem on "Tools > Configure Sign Tools" in the Inno Setup IDE, so this script is
rem portable across machines/CI without per-machine setup.
rem
rem Pass --no-sign to skip signing and build an unsigned installer/DLLs.
rem
rem By default the final installer, an archive of the DLLs and an archive of their .pdb symbol files
rem are also copied to libMTS\dist\win\, ready to attach to a GitHub release; pass --no-dist to skip
rem that.

rem shift below also shifts %0, so capture the script folder before parsing arguments
set "SCRIPT_DIR=%~dp0"

set "SIGN=1"
set "DIST=1"
:parse_args
if "%~1"=="" goto args_done
if /I "%~1"=="--no-sign" (
    set "SIGN=0"
    shift
    goto parse_args
)
if /I "%~1"=="--no-dist" (
    set "DIST=0"
    shift
    goto parse_args
)
echo ERROR: unknown argument: %~1
exit /b 1
:args_done

if not "%SIGN%"=="1" goto config_done

if not exist "%SCRIPT_DIR%sign-config.bat" (
    echo ERROR: %SCRIPT_DIR%sign-config.bat not found. Copy sign-config.bat.example to sign-config.bat and fill in your signing configuration, or pass --no-sign.
    exit /b 1
)
call "%SCRIPT_DIR%sign-config.bat"

if not defined SIGNTOOL (
    echo ERROR: SIGNTOOL not set in sign-config.bat
    exit /b 1
)
if not defined CERT_THUMBPRINT (
    echo ERROR: CERT_THUMBPRINT not set in sign-config.bat
    exit /b 1
)

:config_done

set "ISCC=%ProgramFiles(x86)%\Inno Setup 7\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles%\Inno Setup 7\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 7\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=ISCC.exe"

set "DLL_X64=%SCRIPT_DIR%..\..\Build\windows-x64\Release\LIBMTS.dll"
set "DLL_X86=%SCRIPT_DIR%..\..\Build\windows-x86\Release\LIBMTS.dll"
set "DLL_ARM64=%SCRIPT_DIR%..\..\Build\windows-arm64\Release\LIBMTS_arm64.dll"
set "PDB_X64=%SCRIPT_DIR%..\..\Build\windows-x64\Release\LIBMTS.pdb"
set "PDB_X86=%SCRIPT_DIR%..\..\Build\windows-x86\Release\LIBMTS.pdb"
set "PDB_ARM64=%SCRIPT_DIR%..\..\Build\windows-arm64\Release\LIBMTS_arm64.pdb"

for %%D in ("%DLL_X64%" "%DLL_X86%" "%DLL_ARM64%") do (
    if not exist "%%~D" (
        echo ERROR: %%~D not found, build it first
        exit /b 1
    )
)

rem the build writes each .pdb beside its DLL
for %%D in ("%PDB_X64%" "%PDB_X86%" "%PDB_ARM64%") do (
    if not exist "%%~D" (
        echo ERROR: %%~D not found, delete libMTS\build and build every Windows preset again
        exit /b 1
    )
)

if not "%SIGN%"=="1" goto check_done

if not exist "%SIGNTOOL%" (
    echo ERROR: signtool.exe not found at "%SIGNTOOL%"
    exit /b 1
)

powershell -NoProfile -Command "if ((Test-Path 'Cert:\CurrentUser\My\%CERT_THUMBPRINT%') -or (Test-Path 'Cert:\LocalMachine\My\%CERT_THUMBPRINT%')) { exit 0 } else { exit 1 }" >nul 2>&1
if not errorlevel 1 goto check_done

echo No certificate matching thumbprint %CERT_THUMBPRINT% found in the certificate store.

powershell -NoProfile -Command "if ([Console]::IsInputRedirected) { exit 1 } else { exit 0 }" >nul 2>&1
if errorlevel 1 (
    echo ERROR: not running interactively; pass --no-sign to build unsigned
    exit /b 1
)

set /p "REPLY=Build an unsigned package instead? [y/N] "
set "REPLY_FIRST=%REPLY:~0,1%"
if /I not "%REPLY_FIRST%"=="Y" (
    echo Aborting. Connect/unlock the certificate, or pass --no-sign to build unsigned without asking.
    exit /b 1
)
set "SIGN=0"

:check_done

if "%SIGN%"=="1" (
    for %%D in ("%DLL_X64%" "%DLL_X86%" "%DLL_ARM64%") do (
        "%SIGNTOOL%" sign %SIGN_EXTRA_ARGS% /sha1 %CERT_THUMBPRINT% "%%~D"
        if errorlevel 1 (
            echo ERROR: signing %%~D failed
            exit /b 1
        )
    )
) else (
    echo WARNING: building without code signing
)

rem for developers to bundle the DLLs directly, taken after signing (if enabled) so they match
rem whatever ships in the installer. Starts from nothing so only the current version's files remain
rem rather than accumulating one per build
set "DIST_WIN=%SCRIPT_DIR%..\..\dist\win"
set "DIST_STAGE=%DIST_WIN%\stage"
set "DIST_SYMBOLS_STAGE=%DIST_WIN%\symbols_stage"
if "%DIST%"=="1" (
    if exist "%DIST_WIN%" rd /s /q "%DIST_WIN%"
    mkdir "%DIST_STAGE%\x64"
    mkdir "%DIST_STAGE%\x86"
    mkdir "%DIST_STAGE%\arm64"
    copy /y "%DLL_X64%" "%DIST_STAGE%\x64\LIBMTS.dll" >nul
    copy /y "%DLL_X86%" "%DIST_STAGE%\x86\LIBMTS.dll" >nul
    copy /y "%DLL_ARM64%" "%DIST_STAGE%\arm64\LIBMTS_arm64.dll" >nul
    mkdir "%DIST_SYMBOLS_STAGE%\x64"
    mkdir "%DIST_SYMBOLS_STAGE%\x86"
    mkdir "%DIST_SYMBOLS_STAGE%\arm64"
    copy /y "%PDB_X64%" "%DIST_SYMBOLS_STAGE%\x64\LIBMTS.pdb" >nul
    copy /y "%PDB_X86%" "%DIST_SYMBOLS_STAGE%\x86\LIBMTS.pdb" >nul
    copy /y "%PDB_ARM64%" "%DIST_SYMBOLS_STAGE%\arm64\LIBMTS_arm64.pdb" >nul
)

if exist "%SCRIPT_DIR%build" rd /s /q "%SCRIPT_DIR%build"

if "%SIGN%"=="1" (
    "%ISCC%" /DSIGN "/Shsm=$q%SIGNTOOL%$q sign %SIGN_EXTRA_ARGS% /sha1 %CERT_THUMBPRINT% $f" "%SCRIPT_DIR%MtsEspLibrary_x86_x64.iss"
) else (
    "%ISCC%" "%SCRIPT_DIR%MtsEspLibrary_x86_x64.iss"
)
if errorlevel 1 (
    echo ERROR: installer build failed
    exit /b 1
)

rem The build dir is cleaned above, so it holds exactly the one .exe ISCC just produced.
if not "%DIST%"=="1" goto dist_done
for /f "tokens=3" %%V in ('findstr /c:"MTS_ESP_LIB_VERSION_STRING" "%SCRIPT_DIR%..\..\..\include\version.h"') do set "VERSION=%%~V"
rem Windows' own tar (bsdtar) writes the zip paths with forward slashes, as the zip format requires.
rem Compress-Archive in Windows PowerShell 5.1 writes backslashes, which some tools on macOS and Linux
rem extract as a single file named e.g. "x64\LIBMTS.dll".
set "TAR=%SystemRoot%\System32\tar.exe"
set "DIST_LIBRARIES=%DIST_WIN%\MtsEspLibrary_v%VERSION%_win_libraries.zip"
"%TAR%" -a -c -f "%DIST_LIBRARIES%" -C "%DIST_STAGE%" x64 x86 arm64
if errorlevel 1 (
    echo ERROR: failed to archive the DLLs
    exit /b 1
)
rd /s /q "%DIST_STAGE%"
echo Libraries archived to %DIST_LIBRARIES%
rem signing doesn't change the ids a debugger matches a .pdb to its DLL by
set "DIST_SYMBOLS=%DIST_WIN%\MtsEspLibrary_v%VERSION%_win_symbols.zip"
"%TAR%" -a -c -f "%DIST_SYMBOLS%" -C "%DIST_SYMBOLS_STAGE%" x64 x86 arm64
if errorlevel 1 (
    echo ERROR: failed to archive the symbol files
    exit /b 1
)
rd /s /q "%DIST_SYMBOLS_STAGE%"
echo Symbols archived to %DIST_SYMBOLS%
for %%F in ("%SCRIPT_DIR%build\*.exe") do (
    copy /y "%%F" "%DIST_WIN%\%%~nxF" >nul
    echo Installer copied to %DIST_WIN%\%%~nxF
)

:dist_done

endlocal
