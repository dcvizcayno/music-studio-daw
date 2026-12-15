; Music Studio Windows setup (Inno Setup 6). Built by CI (ADR-0052):
;   iscc /DAppVersion=0.1.0 /DBuildId=abc1234 /DSourceDir=<folder with Music Studio.exe, Sounds and Licences> /DOutputDir=<out> MusicStudio.iss
; Installs for all users under Program Files, adds a Start menu entry, and uninstalls only the
; app itself: songs, settings, logs and autosaves in the user's folders are never removed.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef BuildNumber
  #define BuildNumber "0"
#endif
#ifndef BuildId
  #define BuildId "local"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\build\src\app\MusicStudio_artefacts\Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\package"
#endif

[Setup]
AppId={{6F1B6C1E-7B57-4C1D-9C55-3E0D3F5A2B71}
AppName=Music Studio
AppVersion={#AppVersion}
#if BuildNumber != "0"
AppVerName=Mr Music Studio v{#AppVersion} (Build {#BuildNumber}, {#BuildId})
#else
AppVerName=Mr Music Studio v{#AppVersion} (Local build, {#BuildId})
#endif
VersionInfoVersion={#AppVersion}.0
VersionInfoTextVersion={#AppVersion} (Build {#BuildNumber}, {#BuildId})
AppPublisher=Danyel OZ
AppCopyright=Copyright (c) 2026 Daniel Vizcayno. Free software under the GNU AGPL-3.0-only.
DefaultDirName={autopf}\Music Studio
DefaultGroupName=Music Studio
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename=MusicStudio-Windows-Setup
UninstallDisplayIcon={app}\Music Studio.exe
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#SourceDir}\Music Studio.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\Sounds\*"; DestDir: "{app}\Sounds"; Flags: ignoreversion recursesubdirs
Source: "{#SourceDir}\Licences\*"; DestDir: "{app}\Licences"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\Music Studio"; Filename: "{app}\Music Studio.exe"
Name: "{autodesktop}\Music Studio"; Filename: "{app}\Music Studio.exe"; Tasks: desktopicon

[Registry]
; Double-clicking a .mssong song opens it in Music Studio.
Root: HKA; Subkey: "Software\Classes\.mssong"; ValueType: string; ValueName: ""; ValueData: "MusicStudio.Song"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\MusicStudio.Song"; ValueType: string; ValueName: ""; ValueData: "Music Studio song"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\MusicStudio.Song\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Music Studio.exe,0"
Root: HKA; Subkey: "Software\Classes\MusicStudio.Song\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Music Studio.exe"" ""%1"""

[Run]
Filename: "{app}\Music Studio.exe"; Description: "Open Music Studio"; Flags: nowait postinstall skipifsilent
