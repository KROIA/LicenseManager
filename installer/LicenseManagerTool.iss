; Inno Setup script of the License Management Tool. Built by build-installer.bat, which stages the files and passes
; /DAppVersion=<LIBRARY_VERSION>. Per-user install, no administrator rights, no code signing.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{7E3B5A52-4C1D-4F0A-9B6E-2D8C1A4F7E91}
AppName=License Management Tool
AppVersion={#AppVersion}
AppPublisher=KROIA
DefaultDirName={localappdata}\Programs\LicenseManagerTool
DefaultGroupName=License Management Tool
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\build\installer
OutputBaseFilename=LicenseManagerTool-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\LicenseManagerTool.exe
SetupIconFile=..\examples\LicenseManagerTool\AppIcon.ico
LicenseFile={#SourcePath}..\LICENSE

[Tasks]
Name: "desktopicon"; Description: "Create a desktop icon"; Flags: unchecked

[InstallDelete]
; an upgrade must not mix the files of two bundled Node.js/npm versions
Type: filesandordirs; Name: "{app}\node"

[Files]
Source: "..\build\installer\stage\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{group}\License Management Tool"; Filename: "{app}\LicenseManagerTool.exe"
Name: "{autodesktop}\License Management Tool"; Filename: "{app}\LicenseManagerTool.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\LicenseManagerTool.exe"; Description: "Start the License Management Tool"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Only the caches that npm and wrangler created in the extracted server folder. Projects, instances\ (instance
; configurations) and the keys in %USERPROFILE%\LicenseManagerKeys are user state and stay.
Type: filesandordirs; Name: "{localappdata}\LicenseManagerTool\server\node_modules"
Type: filesandordirs; Name: "{localappdata}\LicenseManagerTool\server\.wrangler"
