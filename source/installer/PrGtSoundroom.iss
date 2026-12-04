; Inno Setup Script for PrGt Soundroom v0.5.0 (Windows x64)
; Run build_windows.bat first so dist\PrGtSoundroom.exe exists.
[Setup]
AppName=PrGt Soundroom
AppVersion=0.5.0
SetupIconFile=..\src\soundroom.ico
UninstallDisplayIcon={app}\PrGtSoundroom.exe
AppPublisher=PrGt Soundroom Contributors
PrivilegesRequired=lowest
AppPublisherURL=https://buymeacoffee.com/prkhrgottem
DefaultDirName={autopf}\PrGt Soundroom
DefaultGroupName=PrGt Soundroom
OutputDir=..\dist
OutputBaseFilename=PrGtSoundroom-Setup-0.5.0-x64
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile=..\LICENSE

[Files]
Source: "..\dist\PrGtSoundroom.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\PrGt Soundroom"; Filename: "{app}\PrGtSoundroom.exe"
Name: "{autodesktop}\PrGt Soundroom"; Filename: "{app}\PrGtSoundroom.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional icons:"

[Run]
Filename: "{app}\PrGtSoundroom.exe"; Description: "Launch PrGt Soundroom"; Flags: nowait postinstall skipifsilent
