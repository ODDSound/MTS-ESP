#include "../../../include/version.h"

#define MyAppName "MTS-ESP Library"
#define MyAppVersion MTS_ESP_LIB_VERSION_STRING
#define MyAppVerName "MTS-ESP Library "+MTS_ESP_LIB_VERSION_STRING
#define MyFileVersion Str(MTS_ESP_LIB_VERSION_INT >> 16)+"."+Str(MTS_ESP_LIB_VERSION_INT & 0xFFFF)
#define MyAppPublisher "ODDSound"
#define MyAppURL "https://github.com/ODDSound/MTS-ESP"
#define MyAppId "008B5D88-9EFD-47B1-94F1-B29D146B08B5"

[Setup]
AppId={#MyAppId}
AppName={#MyAppName}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
AppVerName={#MyAppVerName}
ArchitecturesAllowed=x86compatible x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma
CreateAppDir=no
DisableDirPage=yes
DisableProgramGroupPage=yes
LicenseFile=..\..\..\LICENSE
OutputBaseFilename=MtsEspLibrary_v{#MyAppVersion}
OutputDir=build
PrivilegesRequired=admin
#ifdef SIGN
SignTool=hsm
#endif
VersionInfoVersion={#MyFileVersion}
VersionInfoCopyright=(c){#GetDateTimeString('yyyy', '', '')} {#MyAppPublisher}
VersionInfoDescription={#MyAppVerName}
Uninstallable=yes
WizardSizePercent=100
WizardStyle=modern

[Languages]
Name: english; MessagesFile: compiler:Default.isl

[Files]
Source: ..\..\Build\windows-x64\Release\LIBMTS.dll; DestDir: {commoncf}\MTS-ESP; Flags:ignoreversion; Check: IsWin64
Source: ..\..\res\MTS-ESP.conf; DestDir: {commoncf}\MTS-ESP; Flags: onlyifdoesntexist
Source: ..\..\Build\windows-x86\Release\LIBMTS.dll; DestDir: {commoncf32}\MTS-ESP; Flags: ignoreversion
; for native arm64 plug-ins, x64 plug-ins running under emulation use LIBMTS.dll in the same folder
Source: ..\..\Build\windows-arm64\Release\LIBMTS_arm64.dll; DestDir: {commoncf}\MTS-ESP; Flags: ignoreversion; Check: IsArm64 and Is64BitInstallMode
Source: ..\..\res\MTS-ESP.conf; DestDir: {commoncf32}\MTS-ESP; Flags: onlyifdoesntexist

; a very early version installed the library to the system directory, remove if found there
[InstallDelete]
Type: files; Name: "{sys}\LIBMTS.dll"
Type: files; Name: "{syswow64}\LIBMTS.dll"

; place symlinks in system directory instead, for plug-ins built with a very early version of the API
[Run]
Filename: "{cmd}"; Parameters: "/C mklink ""{sys}\LIBMTS.dll"" ""{commoncf}\MTS-ESP\LIBMTS.dll"""; Check: isWin64; Flags: runhidden
Filename: "{cmd}"; Parameters: "/C mklink ""{syswow64}\LIBMTS.dll"" ""{commoncf32}\MTS-ESP\LIBMTS.dll"""; Flags: runhidden

; the symlinks above are created via [Run], not [Files], so the automatic uninstaller doesn't know about them on its own
[UninstallDelete]
Type: files; Name: "{sys}\LIBMTS.dll"
Type: files; Name: "{syswow64}\LIBMTS.dll"
