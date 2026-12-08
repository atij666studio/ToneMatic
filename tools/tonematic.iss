; ToneMatic's Windows installer (Inno Setup 6). Built by tools\package-windows.ps1,
; which stages the files first and passes:
;   /DAppVersion=<x.y.z>  /DStageDir=<staged folder>  /DOutDir=<where setup.exe goes>

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef StageDir
  #error StageDir must be given (run tools\package-windows.ps1)
#endif
#ifndef OutDir
  #define OutDir "."
#endif

[Setup]
AppId={{6F1E2B3C-7A4D-4E8F-9B21-5C3D0A7E4F10}
AppName=ToneMatic
AppVersion={#AppVersion}
AppPublisher=ATIJ 666 Studio
; Per user, like ToneMatic Setup (no admin rights; {autopf} is then
; %LOCALAPPDATA%\Programs and HKA is HKCU).
PrivilegesRequired=lowest
DefaultDirName={autopf}\Tonematic
DefaultGroupName=ToneMatic
UninstallDisplayIcon={app}\Tonematic.exe
OutputDir={#OutDir}
OutputBaseFilename=Tonematic-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
ChangesAssociations=yes
DisableProgramGroupPage=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"
Name: "sessions"; Description: "Open ToneMatic sessions (.tracktionedit) with ToneMatic"; GroupDescription: "Files:"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\ToneMatic"; Filename: "{app}\Tonematic.exe"
Name: "{autodesktop}\ToneMatic"; Filename: "{app}\Tonematic.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.tracktionedit"; ValueType: string; ValueName: ""; ValueData: "Tonematic.Session"; Flags: uninsdeletevalue; Tasks: sessions
Root: HKA; Subkey: "Software\Classes\Tonematic.Session"; ValueType: string; ValueName: ""; ValueData: "ToneMatic Session"; Flags: uninsdeletekey; Tasks: sessions
Root: HKA; Subkey: "Software\Classes\Tonematic.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Tonematic.exe,0"; Tasks: sessions
Root: HKA; Subkey: "Software\Classes\Tonematic.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Tonematic.exe"" ""%1"""; Tasks: sessions

[Run]
Filename: "{app}\Tonematic.exe"; Description: "Start ToneMatic"; Flags: nowait postinstall skipifsilent
