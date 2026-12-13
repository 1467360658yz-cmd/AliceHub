#define Payload "..\..\build-windows\portable-stage\AliceHub"
[Setup]
AppId=TomorrowX6.AliceHub
AppName=AliceHub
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
Compression=lzma2/fast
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
