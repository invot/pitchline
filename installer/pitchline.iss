#ifndef ProductVersion
  #define ProductVersion "0.1.0"
#endif
#define StageDir "..\dist\stage"

[Setup]
AppId={{D7854185-3B1A-498C-90AD-D1714ED9F48A}
AppName=pitchline
AppVersion={#ProductVersion}
AppPublisher=Cdbx
AppPublisherURL=https://github.com/invot/pitchline
DefaultDirName={autopf}\Cdbx\pitchline
DefaultGroupName=pitchline
DisableProgramGroupPage=yes
SetupIconFile={#StageDir}\pitchline.ico
OutputDir=..\dist
OutputBaseFilename=pitchline-{#ProductVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
UninstallDisplayIcon={app}\pitchline.exe

[Types]
Name: "full"; Description: "Standalone app and VST3 plugin"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "standalone"; Description: "Standalone application"; Types: full
Name: "vst3"; Description: "VST3 plugin (64-bit)"; Types: full

[Files]
Source: "{#StageDir}\Standalone\pitchline.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "{#StageDir}\VST3\pitchline.vst3\*"; DestDir: "{commoncf64}\VST3\pitchline.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{group}\pitchline"; Filename: "{app}\pitchline.exe"; Components: standalone
