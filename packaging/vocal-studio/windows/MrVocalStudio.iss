; Mr. Vocal Studio Desktop Edition - Windows Installer (Inno Setup 6)
;
; Build example:
;   iscc /DAppVersion=0.1.0 /DBuildNumber=42 /DBuildId=abc1234 \
;        /DStandaloneSourceDir=<dir-with-exe> \
;        /DVst3SourceDir=<dir-with-Mr. Vocal Studio.vst3> \
;        /DLicencesDir=<dir-with-licences> \
;        /DOutputDir=<out> \
;        packaging\vocal-studio\windows\MrVocalStudio.iss
;
; Installs selectable Standalone App and/or 64-bit VST3 plug-in for all users.
; User presets, sessions, recordings, and preferences are never removed during
; upgrades, component changes, or uninstall.

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef BuildNumber
  #define BuildNumber "0"
#endif
#ifndef BuildId
  #define BuildId "local"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\..\stage\windows"
#endif
#ifndef StandaloneSourceDir
  #define StandaloneSourceDir SourceDir
#endif
#ifndef Vst3SourceDir
  #define Vst3SourceDir SourceDir + "\Mr. Vocal Studio.vst3"
#endif
#ifndef LicencesDir
  #define LicencesDir SourceDir + "\Licences"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\..\package"
#endif
#ifndef OutputBaseFilename
  #define OutputBaseFilename "MrVocalStudio-Desktop-" + AppVersion + "-Windows-x64-Setup"
#endif

[Setup]
AppId={{8C4E2A91-5D13-4F7A-B2E0-9A61D3C4E802}
AppName=Mr. Vocal Studio
AppVersion={#AppVersion}
#if BuildNumber != "0"
AppVerName=Mr. Vocal Studio v{#AppVersion} (Build {#BuildNumber}, {#BuildId})
#else
AppVerName=Mr. Vocal Studio v{#AppVersion} (Local build, {#BuildId})
#endif
VersionInfoVersion={#AppVersion}.0
VersionInfoTextVersion={#AppVersion} (Build {#BuildNumber}, {#BuildId})
AppPublisher=Danyel OZ
AppCopyright=Copyright (c) 2026 Daniel Vizcayno. Free software under the GNU AGPL-3.0-only.
DefaultDirName={autopf}\Danyel OZ\Mr. Vocal Studio
DefaultGroupName=Danyel OZ\Mr. Vocal Studio
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}
UninstallDisplayName=Mr. Vocal Studio
UninstallDisplayIcon={app}\Mr. Vocal Studio.exe
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
PrivilegesRequired=admin
ChangesAssociations=yes
CloseApplications=no
RestartApplications=no

[Types]
Name: "full"; Description: "Full installation (Standalone App + VST3 Plug-in)"
Name: "standalone"; Description: "Standalone App only"
Name: "vst3"; Description: "VST3 Plug-in only"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "standalone"; Description: "Mr. Vocal Studio Standalone App"; Types: full standalone custom
Name: "vst3"; Description: "Mr. Vocal Studio VST3 Plug-in (64-bit)"; Types: full vst3 custom

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Components: standalone; Flags: unchecked

[Files]
; Standalone App component
Source: "{#StandaloneSourceDir}\Mr. Vocal Studio.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "{#LicencesDir}\*"; DestDir: "{app}\Licences"; Components: standalone; Flags: ignoreversion recursesubdirs createallsubdirs

; 64-bit VST3 Plug-in component (full bundle layout including Contents\x86_64-win\Mr. Vocal Studio.vst3)
Source: "{#Vst3SourceDir}\*"; DestDir: "{commoncf64}\VST3\Mr. Vocal Studio.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#LicencesDir}\*"; DestDir: "{commoncf64}\VST3\Mr. Vocal Studio.vst3\Contents\Resources\Licences"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Danyel OZ\Mr. Vocal Studio"; Filename: "{app}\Mr. Vocal Studio.exe"; Components: standalone
Name: "{autodesktop}\Mr. Vocal Studio"; Filename: "{app}\Mr. Vocal Studio.exe"; Components: standalone; Tasks: desktopicon

[Registry]
; File association for .mvsession (Standalone App only)
Root: HKA; Subkey: "Software\Classes\.mvsession"; ValueType: string; ValueName: ""; ValueData: "MrVocalStudio.Session"; Components: standalone; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Session"; ValueType: string; ValueName: ""; ValueData: "Mr. Vocal Studio Session"; Components: standalone; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Mr. Vocal Studio.exe,0"; Components: standalone
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Mr. Vocal Studio.exe"" ""%1"""; Components: standalone

; File association for .mvpreset (Standalone App only)
Root: HKA; Subkey: "Software\Classes\.mvpreset"; ValueType: string; ValueName: ""; ValueData: "MrVocalStudio.Preset"; Components: standalone; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Preset"; ValueType: string; ValueName: ""; ValueData: "Mr. Vocal Studio Preset"; Components: standalone; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Preset\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Mr. Vocal Studio.exe,0"; Components: standalone
Root: HKA; Subkey: "Software\Classes\MrVocalStudio.Preset\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Mr. Vocal Studio.exe"" ""%1"""; Components: standalone

[Run]
Filename: "{app}\Mr. Vocal Studio.exe"; Description: "Launch Mr. Vocal Studio"; Components: standalone; Flags: nowait postinstall skipifsilent

[Code]
function FindRunningProcesses(const ProcessNames: TArrayOfString): String;
var
  WbemLocator, WbemServices, ProcessSet: Variant;
  I: Integer;
  Query: String;
  FoundList: String;
begin
  Result := '';
  FoundList := '';
  try
    WbemLocator := CreateOleObject('WbemScripting.SWbemLocator');
    WbemServices := WbemLocator.ConnectServer('localhost', 'root\CIMV2');
    for I := 0 to GetArrayLength(ProcessNames) - 1 do
    begin
      Query := Format('SELECT Name FROM Win32_Process WHERE Name LIKE ''%s''', [ProcessNames[I]]);
      ProcessSet := WbemServices.ExecQuery(Query);
      if not VarIsNull(ProcessSet) and (ProcessSet.Count > 0) then
      begin
        if FoundList <> '' then
          FoundList := FoundList + ', ';
        FoundList := FoundList + ProcessNames[I];
      end;
    end;
    Result := FoundList;
  except
    Log('Process detection via WMI unavailable; skipping running-host check.');
    Result := '';
  end;
end;

function DetectRunningAudioHosts(): String;
var
  Targets: TArrayOfString;
begin
  SetArrayLength(Targets, 14);
  Targets[0] := 'Mr. Vocal Studio.exe';
  Targets[1] := 'Ableton Live%.exe';
  Targets[2] := 'Live.exe';
  Targets[3] := 'FL64.exe';
  Targets[4] := 'FL.exe';
  Targets[5] := 'Cubase%.exe';
  Targets[6] := 'Nuendo%.exe';
  Targets[7] := 'Reaper.exe';
  Targets[8] := 'Studio One.exe';
  Targets[9] := 'ProTools.exe';
  Targets[10] := 'Bitwig Studio.exe';
  Targets[11] := 'Cakewalk.exe';
  Targets[12] := 'Reason.exe';
  Targets[13] := 'Music Studio.exe';
  Result := FindRunningProcesses(Targets);
end;

procedure CheckDuplicateVst3Copies();
var
  CanonicalPath: String;
  AlternatePaths: TArrayOfString;
  Duplicates: String;
  I: Integer;
  Candidate: String;
begin
  if not WizardIsComponentSelected('vst3') then
    Exit;

  CanonicalPath := ExpandConstant('{commoncf64}\VST3\Mr. Vocal Studio.vst3');
  SetArrayLength(AlternatePaths, 3);
  AlternatePaths[0] := ExpandConstant('{localappdata}\Programs\Common\VST3\Mr. Vocal Studio.vst3');
  AlternatePaths[1] := ExpandConstant('{commoncf64}\VST3\Danyel OZ\Mr. Vocal Studio.vst3');
  AlternatePaths[2] := ExpandConstant('{localappdata}\Programs\Common\VST3\Danyel OZ\Mr. Vocal Studio.vst3');

  Duplicates := '';
  for I := 0 to GetArrayLength(AlternatePaths) - 1 do
  begin
    Candidate := AlternatePaths[I];
    if (CompareText(Candidate, CanonicalPath) <> 0) and (DirExists(Candidate) or FileExists(Candidate)) then
    begin
      Log('Duplicate VST3 copy detected at alternate path (left untouched): ' + Candidate);
      if Duplicates <> '' then
        Duplicates := Duplicates + #13#10;
      Duplicates := Duplicates + '  - ' + Candidate;
    end;
  end;

  if Duplicates <> '' then
  begin
    Log('Canonical VST3 install path is: ' + CanonicalPath);
    if not WizardSilent then
    begin
      MsgBox(
        'Another copy of Mr. Vocal Studio VST3 was detected in an alternate VST3 folder:' + #13#10 + #13#10 +
        Duplicates + #13#10 + #13#10 +
        'This installer will install to the standard 64-bit VST3 location:' + #13#10 +
        '  ' + CanonicalPath + #13#10 + #13#10 +
        'No alternate files were deleted. To avoid duplicate plug-in entries in your DAW, remove older copies manually if desired.',
        mbInformation, MB_OK);
    end;
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpSelectComponents then
  begin
    if (not WizardIsComponentSelected('standalone')) and (not WizardIsComponentSelected('vst3')) then
    begin
      if not WizardSilent then
        MsgBox('Please select at least one component to install (Standalone App or VST3 Plug-in).', mbError, MB_OK);
      Result := False;
      Exit;
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  RunningHosts: String;
  Choice: Integer;
begin
  Result := '';
  CheckDuplicateVst3Copies();

  RunningHosts := DetectRunningAudioHosts();
  while RunningHosts <> '' do
  begin
    Log('Detected running application or DAW host before install: ' + RunningHosts);
    if WizardSilent then
    begin
      Log('Silent install mode: continuing without force-closing running applications.');
      Break;
    end;

    Choice := MsgBox(
      'The following audio application(s) are currently running:' + #13#10 + #13#10 +
      '  ' + RunningHosts + #13#10 + #13#10 +
      'Please save your work and close them before continuing so Mr. Vocal Studio files can be updated cleanly.' + #13#10 + #13#10 +
      'Click Retry after closing them, or Cancel to abort installation.',
      mbConfirmation, MB_RETRYCANCEL);

    if Choice = IDCANCEL then
    begin
      Result := 'Installation cancelled because audio applications were still running (' + RunningHosts + ').';
      Exit;
    end;

    RunningHosts := DetectRunningAudioHosts();
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    Log('Install completed. User presets, sessions, recordings, and preferences in user profile directories are preserved.');
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    Log('Uninstall completed. User presets, sessions, recordings, and preferences in AppData/Documents were preserved.');
  end;
end;
