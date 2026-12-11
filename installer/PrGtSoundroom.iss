; PrGt Soundroom v3.0.0 Studio Apex Edition — Inno Setup 6 Windows Installer Script
; Embeds custom Obsidian/Amber/Cyan multi-resolution app icon across setup, shortcuts, and .prgt files

#define MyAppName "PrGt Soundroom"
#define MyAppVersion "3.0.0"
#define MyAppPublisher "PrGt Audio"
#define MyAppExeName "PrGtSoundroom.exe"

[Setup]
AppId={{7F9B2D3E-44A1-4C5E-9A7D-2C8B6E4F1092}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
SetupIconFile=..\assets\prgt_soundroom.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
OutputDir=..\dist
OutputBaseFilename=PrGtSoundroom-Setup-{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesAssociations=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "assocprgt"; Description: "Associate .prgt project files with {#MyAppName}"; GroupDescription: "File Associations:"

[Files]
Source: "..\build\Release\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\prgt_soundroom.ico"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\assets\prgt_soundroom_512.png"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\assets\prgt_soundroom.ico"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\assets\prgt_soundroom.ico"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.prgt"; ValueType: string; ValueName: ""; ValueData: "PrGtSoundroom.Project"; Flags: uninsdeletevalue; Tasks: assocprgt
Root: HKA; Subkey: "Software\Classes\PrGtSoundroom.Project"; ValueType: string; ValueName: ""; ValueData: "PrGt Soundroom Project"; Flags: uninsdeletekey; Tasks: assocprgt
Root: HKA; Subkey: "Software\Classes\PrGtSoundroom.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\assets\prgt_soundroom.ico,0"; Tasks: assocprgt
Root: HKA; Subkey: "Software\Classes\PrGtSoundroom.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Tasks: assocprgt

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent
