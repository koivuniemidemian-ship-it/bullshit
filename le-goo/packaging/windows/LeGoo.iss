; Inno Setup script for Le Goo (Windows VST3)
; Built by .github/workflows/le-goo-windows.yml — run from le-goo/ with:
;   iscc packaging\windows\LeGoo.iss

#define AppVersion "1.0.0"

[Setup]
AppId={{6F3C2B1A-9C1E-4E7B-9A55-1E60B0A7C0DE}
AppName=Le Goo
AppVersion={#AppVersion}
AppPublisher=ballhogaudio
AppVerName=Le Goo {#AppVersion} (ballhogaudio)
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
OutputDir=..\..\dist
OutputBaseFilename=Le Goo Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequired=admin
UninstallDisplayName=Le Goo (ballhogaudio)
UninstallFilesDir={commonappdata}\ballhogaudio\Le Goo
WizardStyle=modern

[Messages]
WelcomeLabel2=This installs the Le Goo VST3 plugin into%n%nC:\Program Files\Common Files\VST3%n%nThen rescan plugins in your DAW. Le Goo is listed under ballhogaudio.

[Files]
Source: "..\..\build\LeGoo_artefacts\Release\VST3\Le Goo.vst3\*"; DestDir: "{commoncf64}\VST3\Le Goo.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Le Goo.vst3"
