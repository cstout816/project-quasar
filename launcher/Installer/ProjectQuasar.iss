#ifndef QuasarDisplayName
  #define QuasarDisplayName "Project Quasar"
#endif
#ifndef QuasarAppId
  #define QuasarAppId "ProjectQuasar.Windows.x64"
#endif

[Setup]
AppId={#QuasarAppId}
AppName={#QuasarDisplayName}
AppVersion={#QuasarVersion}
AppPublisher=Project Quasar
AppPublisherURL=https://github.com/cstout816/project-quasar
AppUpdatesURL=https://github.com/cstout816/project-quasar/releases
DefaultDirName={localappdata}\Programs\{#QuasarDisplayName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
SetupArchitecture=x64
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
WizardStyle=modern
SetupIconFile=..\App\Quasar.ico
UninstallDisplayIcon={app}\ProjectQuasar.exe
OutputDir={#QuasarOutput}
OutputBaseFilename=quasar-setup-{#QuasarVersion}-win-x64
VersionInfoVersion={#QuasarVersion}
CloseApplications=no
RestartApplications=no
Compression=lzma2
SolidCompression=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.exe"; Flags: dontcopy
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.dll"; Flags: dontcopy
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.deps.json"; Flags: dontcopy
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.runtimeconfig.json"; Flags: dontcopy
Source: "{#QuasarBuild}\guard\Core.dll"; DestName: "Quasar.Guard.Core.dll"; Flags: dontcopy
Source: "{#QuasarBuild}\bootstrap\ProjectQuasar.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QuasarBuild}\bootstrap\ProjectQuasar.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QuasarBuild}\bootstrap\ProjectQuasar.deps.json"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QuasarBuild}\bootstrap\ProjectQuasar.runtimeconfig.json"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QuasarBuild}\bootstrap\Core.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QuasarBuild}\app\Quasar.Launcher.exe"; DestDir: "{app}\bundled"; Flags: ignoreversion; Check: ReplaceBundle
Source: "{#QuasarBuild}\app\Quasar.Launcher.dll"; DestDir: "{app}\bundled"; Flags: ignoreversion; Check: ReplaceBundle
Source: "{#QuasarBuild}\app\Quasar.Launcher.deps.json"; DestDir: "{app}\bundled"; Flags: ignoreversion; Check: ReplaceBundle
Source: "{#QuasarBuild}\app\Quasar.Launcher.runtimeconfig.json"; DestDir: "{app}\bundled"; Flags: ignoreversion; Check: ReplaceBundle
Source: "{#QuasarBuild}\app\Core.dll"; DestDir: "{app}\bundled"; Flags: ignoreversion; Check: ReplaceBundle
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.exe"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.dll"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.deps.json"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "{#QuasarBuild}\guard\Quasar.SetupGuard.runtimeconfig.json"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "{#QuasarBuild}\guard\Core.dll"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "{#QuasarBuild}\quasar-setup.marker"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
#ifdef QuasarFixturePlayer
Name: "{userprograms}\{#QuasarDisplayName}"; Filename: "{app}\ProjectQuasar.exe"; WorkingDir: "{app}"; Parameters: "--user-root ""{#QuasarFixturePlayer}"""
Name: "{userdesktop}\{#QuasarDisplayName}"; Filename: "{app}\ProjectQuasar.exe"; WorkingDir: "{app}"; Parameters: "--user-root ""{#QuasarFixturePlayer}"""; Tasks: desktopicon
#else
Name: "{userprograms}\{#QuasarDisplayName}"; Filename: "{app}\ProjectQuasar.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\{#QuasarDisplayName}"; Filename: "{app}\ProjectQuasar.exe"; WorkingDir: "{app}"; Tasks: desktopicon
#endif

[Code]
const
  RuntimeUrl = 'https://dotnet.microsoft.com/en-us/download/dotnet/10.0';
  BusyMessage = 'Close ProjectQuasar.exe, the launcher, and the game before running Setup.';

var
  Lease: THandle;
  LeasePath: String;
  KeepBundle: Boolean;
  ExtractedGuard: Boolean;
  CanCleanUpdates: Boolean;
  UninstallStarted: Boolean;

function CreateFile(const Name: String; Access, Share: Cardinal; Security: NativeUInt;
  Disposition, Flags: Cardinal; TemplateFile: THandle): THandle;
  external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle(Handle: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';

function HasFramework(const Root, Framework, RequiredFile: String): Boolean;
var
  Search: TFindRec;
  Base: String;
begin
  Result := False;
  Base := AddBackslash(Root) + 'shared\' + Framework + '\';
  if FindFirst(Base + '10.0.*', Search) then
  begin
    try
      repeat
        if (Search.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0) and
           (Pos('-', Search.Name) = 0) and FileExists(Base + Search.Name + '\' + RequiredFile) then
        begin
          Result := True;
          Exit;
        end;
      until not FindNext(Search);
    finally
      FindClose(Search);
    end;
  end;
end;

function RuntimeAvailable: Boolean;
var
  Root: String;
begin
  Root := GetEnv('DOTNET_ROOT_X64');
  if Root = '' then Root := GetEnv('DOTNET_ROOT');
  if Root = '' then
    if not RegQueryStringValue(HKLM64, 'SOFTWARE\dotnet\Setup\InstalledVersions\x64', 'InstallLocation', Root) then
      Root := ExpandConstant('{commonpf64}\dotnet');
  Result := HasFramework(Root, 'Microsoft.NETCore.App', 'coreclr.dll') and
    HasFramework(Root, 'Microsoft.WindowsDesktop.App', 'System.Windows.Forms.dll');
end;

function AcquireLease: Boolean;
begin
  LeasePath := ExpandConstant('{app}\bootstrap.lock');
  Lease := CreateFile(LeasePath, $C0000000, 0, 0, 4, $00200080, 0);
  Result := Lease <> THandle(-1);
  if not Result then Lease := 0;
end;

procedure ReleaseLease;
begin
  if Lease <> 0 then
  begin
    CloseHandle(Lease);
    Lease := 0;
  end;
end;

function RunGuard(const Guard, Verb: String; var MessageText: String): Integer;
var
  ErrorFile, Args: String;
  RawError: AnsiString;
begin
  ErrorFile := ExpandConstant('{tmp}\quasar-maintenance-error.txt');
  DeleteFile(ErrorFile);
  Args := Verb + ' "' + RemoveBackslashUnlessRoot(ExpandConstant('{app}')) + '" "{#QuasarVersion}" "' + ErrorFile + '"';
  if not Exec(Guard, Args, ExtractFileDir(Guard), SW_HIDE, ewWaitUntilTerminated, Result) then
    Result := -1;
  if (Result <> 0) and (Result <> 10) then
  begin
    if LoadStringFromFile(ErrorFile, RawError) then
      MessageText := UTF8Decode(RawError)
    else
      MessageText := 'Setup could not verify this installation. Check that the x64 .NET 10 Desktop Runtime is working.';
    Log(MessageText);
  end;
end;

function ReplaceBundle: Boolean;
begin
  Result := not KeepBundle;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
  BrowserCode: Integer;
  Target, Player: String;
begin
  Result := '';
  if not RuntimeAvailable then
  begin
    Result := 'Install the x64 .NET 10 Desktop Runtime from Microsoft, then run Setup again.';
    if not WizardSilent and
       (SuppressibleMsgBox(Result + #13#10 + 'Open the Microsoft download page?', mbConfirmation, MB_YESNO, IDNO) = IDYES) then
      ShellExec('open', RuntimeUrl, '', '', SW_SHOWNORMAL, ewNoWait, BrowserCode);
    Exit;
  end;

  Target := Lowercase(AddBackslash(ExpandConstant('{app}')));
  Player := Lowercase(AddBackslash(ExpandConstant('{localappdata}\Project Quasar')));
  if (Pos(Target, Player) = 1) or (Pos(Player, Target) = 1) then
  begin
    Result := 'Choose an installation directory separate from your Project Quasar player data.';
    Exit;
  end;
  if not ForceDirectories(ExpandConstant('{app}')) or not AcquireLease then
  begin
    Result := BusyMessage;
    Exit;
  end;

  if not ExtractedGuard then
  begin
    ExtractTemporaryFiles('{tmp}\Quasar.SetupGuard.*');
    ExtractTemporaryFile('Quasar.Guard.Core.dll');
    if not RenameFile(ExpandConstant('{tmp}\Quasar.Guard.Core.dll'), ExpandConstant('{tmp}\Core.dll')) then
      RaiseException('Could not prepare the setup verification tool.');
    ExtractedGuard := True;
  end;
  Code := RunGuard(ExpandConstant('{tmp}\Quasar.SetupGuard.exe'), 'install', Result);
  KeepBundle := Code = 10;
  if (Code <> 0) and (Code <> 10) then ReleaseLease;
end;

procedure DeinitializeSetup;
begin
  ReleaseLease;
end;

function InitializeUninstall: Boolean;
var
  MessageText: String;
begin
  Result := AcquireLease;
  if not Result then
  begin
    SuppressibleMsgBox(BusyMessage, mbError, MB_OK, IDOK);
    Exit;
  end;
  // With a missing prerequisite, Inno can still remove its own files and shortcuts.
  // Leave the managed cache and journal intact when the guard cannot run.
  CanCleanUpdates := RuntimeAvailable;
  if CanCleanUpdates then
  begin
    Result := RunGuard(ExpandConstant('{app}\maintenance\Quasar.SetupGuard.exe'), 'check-uninstall', MessageText) = 0;
    if not Result then
      SuppressibleMsgBox(MessageText, mbError, MB_OK, IDOK);
  end;
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  MessageText: String;
begin
  if Step = usUninstall then
  begin
    UninstallStarted := True;
    if CanCleanUpdates then
      if RunGuard(ExpandConstant('{app}\maintenance\Quasar.SetupGuard.exe'), 'uninstall', MessageText) <> 0 then
        SuppressibleMsgBox('Some managed update files were retained. ' + MessageText, mbInformation, MB_OK, IDOK);
  end;
end;

procedure DeinitializeUninstall;
begin
  ReleaseLease;
  if UninstallStarted then
  begin
    DeleteFile(LeasePath);
    RemoveDir(ExpandConstant('{app}'));
  end;
end;
