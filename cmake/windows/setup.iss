#define Payload "..\..\build-windows\portable-stage\AliceHub"
[Setup]
AppId=TomorrowX6.AliceHub
AppName=AliceHub
AppMutex=AliceHub_SingleInstance_Mutex
AppVersion={#BuildId}
AppPublisher=TomorrowX6
AppPublisherURL=https://github.com/TomorrowX6/AliceHub
DefaultDirName={localappdata}\Programs\AliceHub
PrivilegesRequired=lowest
MinVersion=10.0.19041
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
SetupIconFile=..\..\windows\AliceHub.WinUI\Assets\AliceHub.ico
UninstallDisplayIcon={app}\AliceHub.exe
OutputDir=..\..
OutputBaseFilename=AliceHub-{#BuildId}-windows-x86_64-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
#if FileExists(AddBackslash(CompilerPath) + "Languages\ChineseSimplified.isl")
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#endif
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
; Only uninstall files owned by Setup. AliceHub-data must survive uninstall.
Source: "{#Payload}\*"; DestDir: "{app}"; Excludes: "\AliceHub-data\*"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{userprograms}\AliceHub"; Filename: "{app}\AliceHub.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\AliceHub"; Filename: "{app}\AliceHub.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\AliceHub.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,AliceHub}"; Flags: nowait postinstall skipifsilent

[Code]
// Only reclaim unmodified files shipped by 2062a19. Never scan user folders.
procedure RemoveOldFile(RelativePath, ExpectedHash: String);
var
  Path, ActualHash: String;
begin
  Path := ExpandConstant('{app}\') + RelativePath;
  if FileExists(Path) then
  begin
    try
      ActualHash := Lowercase(GetSHA256OfFile(Path));
      if ActualHash <> ExpectedHash then
      begin
        Log('Preserving modified file: ' + RelativePath);
        Exit;
      end;
      Log('Removing original duplicate: ' + RelativePath);
      DeleteFile(Path);
    except
      Log('Skipping unreadable legacy file: ' + RelativePath);
    end;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then Exit;
  RemoveOldFile('AliceHub.Core.pdb', '53219b23455f7c96287f23b8cc04d422330beef1effe705406821904004d548a');
  RemoveOldFile('AliceHub.pdb', '0e237198d527c1999090743476d696424a541b5e1e270754042434dd3b41a4bc');
  RemoveOldFile('libSkiaSharp.pdb', '9fa70aeff3122bcceae15cd89d9d2f3c88c8d382122ef70ad694a76d119dcc6e');
  RemoveOldFile('engines\share\alicehub\fonts\mincho.ttf', 'a57a34b464325bce7cb2bb6bbcf7ef81c2c5eea7897cbd8acbfbdc2eb8ad695c');
  RemoveOldFile('engines\share\alicehub\xsystem35\fonts\MTLc3m.ttf', 'b9e87fd7e4e5112b7bcc8c3486c19a23379e4520b36b5c049ecfd40731556a51');
  RemoveOldFile('engines\share\alicehub\xsystem35\fonts\mincho.ttf', 'a57a34b464325bce7cb2bb6bbcf7ef81c2c5eea7897cbd8acbfbdc2eb8ad695c');
  RemoveOldFile('engines\share\alicehub\xsystem35\soundfonts\TimGM6mb.sf2', 'c5378b62028c920cb11e4803327983fee2f2cdff5dc89c708e39da417e51c854');
  RemoveOldFile('engines\share\alicehub\xsystem4\fonts\HanaMinA.ttf', '7ca87559414474848fc513a8d8eb42d5b0f8194c30c2abdfbfedff5398ec88d7');
  RemoveOldFile('engines\share\alicehub\xsystem4\fonts\VL-Gothic-Regular.ttf', 'f862be2fb640f02f7bbf8ab000c867eb020e29bc1faf0e08c6bbae328b5b9bf8');
  RemoveOldFile('engines\share\system3\fonts\MTLc3m.ttf', 'b9e87fd7e4e5112b7bcc8c3486c19a23379e4520b36b5c049ecfd40731556a51');
  RemoveOldFile('engines\share\xsystem35\fonts\MTLc3m.ttf', 'b9e87fd7e4e5112b7bcc8c3486c19a23379e4520b36b5c049ecfd40731556a51');
  RemoveOldFile('engines\share\xsystem35\fonts\mincho.ttf', 'a57a34b464325bce7cb2bb6bbcf7ef81c2c5eea7897cbd8acbfbdc2eb8ad695c');
end;
