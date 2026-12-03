; Windows installer for A1Edit, made by bin/package-windows.ps1 from the
; deployed dist\A1Edit folder:
;   iscc /DAppVersion=0.1.0 /DSourceDir=dist\A1Edit /DOutputDir=dist bin\a1edit.iss

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif

[Setup]
AppId={{6F1C2A9E-4B7D-4E1A-9A1E-A1ED17000001}
AppName=A1Edit
AppVersion={#AppVersion}
AppPublisher=Pane Labs
AppPublisherURL=https://github.com/panelab/a1edit
AppSupportURL=https://github.com/panelab/a1edit/issues
DefaultDirName={autopf}\A1Edit
DefaultGroupName=A1Edit
UninstallDisplayIcon={app}\a1edit.exe
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
LicenseFile={#SourceDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=A1Edit-{#AppVersion}-windows-x64-setup

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "associate"; Description: "Open .a1edit projects with A1Edit"; GroupDescription: "File types:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\A1Edit"; Filename: "{app}\a1edit.exe"
Name: "{group}\Uninstall A1Edit"; Filename: "{uninstallexe}"
Name: "{autodesktop}\A1Edit"; Filename: "{app}\a1edit.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.a1edit"; ValueType: string; ValueName: ""; ValueData: "A1Edit.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project"; ValueType: string; ValueName: ""; ValueData: "A1Edit project"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\a1edit.exe,0"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\a1edit.exe"" ""%1"""; Tasks: associate

[Run]
Filename: "{app}\a1edit.exe"; Description: "{cm:LaunchProgram,A1Edit}"; Flags: nowait postinstall skipifsilent
