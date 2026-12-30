; The Windows installer. scripts\package.bat fills build-Release\package and then runs this with Inno Setup 6.
; It installs for the current user only, so it needs no administrator. Sessions, presets and settings
; are in %APPDATA%\Son and stay when Son is removed.

#ifndef Version
  #error Run scripts\package.bat, which passes the version
#endif
#define Stage "..\build-Release\package\Son"

[Setup]
; Never change the id: it is how an update finds the version before it.
AppId={{8E0B6B53-7C0E-4E0B-9B1C-50A4C6D1F2A7}
AppName=Son
AppVersion={#Version}
AppVerName=Son {#Version}
AppPublisher=Son
VersionInfoVersion={#Version}
DefaultDirName={autopf}\Son
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\dist
OutputBaseFilename=Son-{#Version}-Setup
SetupIconFile=..\build-Release\Source\Son_artefacts\JuceLibraryCode\icon.ico
UninstallDisplayIcon={app}\Son.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes
CloseApplications=yes

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\Son"; Filename: "{app}\Son.exe"
Name: "{autodesktop}\Son"; Filename: "{app}\Son.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.sonsession\OpenWithProgids"; ValueType: string; ValueName: "Son.Session"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\.sonproj\OpenWithProgids"; ValueType: string; ValueName: "Son.Project"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\Son.Session"; ValueType: string; ValueData: "Son session"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Son.Session\DefaultIcon"; ValueType: string; ValueData: "{app}\Son.exe,0"
Root: HKA; Subkey: "Software\Classes\Son.Session\shell\open\command"; ValueType: string; ValueData: """{app}\Son.exe"" ""%1"""
Root: HKA; Subkey: "Software\Classes\Son.Project"; ValueType: string; ValueData: "Son project"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Son.Project\DefaultIcon"; ValueType: string; ValueData: "{app}\Son.exe,0"
Root: HKA; Subkey: "Software\Classes\Son.Project\shell\open\command"; ValueType: string; ValueData: """{app}\Son.exe"" ""%1"""

[Run]
Filename: "{app}\Son.exe"; Description: "{cm:LaunchProgram,Son}"; Flags: nowait postinstall skipifsilent
