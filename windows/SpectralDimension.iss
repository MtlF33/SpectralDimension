; Spectral Dimension installer (Inno Setup 6).
; Build:  ISCC.exe windows\SpectralDimension.iss   ->  dist\windows\SpectralDimension-Setup-<version>.exe
; Installs the VST3 bundle into the standard Windows VST3 folder.
; Keep AppVersion in step with project(... VERSION ...) in CMakeLists.txt.

#define AppName      "Spectral Dimension"
#define AppVersion   "1.0.0"
#define AppPublisher "33Audio"
#define BundleName   "Spectral Dimension.vst3"
#define Vst3Bundle   "..\build\SpectralDimension_artefacts\Release\VST3\Spectral Dimension.vst3"

[Setup]
; Never change AppId: it is how Windows knows a new installer updates the same program.
AppId={{8A622869-CB5B-4CFE-9BF7-0BE9F20A2BAA}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
VersionInfoVersion={#AppVersion}
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
DirExistsWarning=no
UsePreviousAppDir=no
; The uninstaller and the manual live here, not inside the VST3 folder that music software scans.
UninstallFilesDir={commonpf64}\{#AppPublisher}\{#AppName}
UninstallDisplayName={#AppName} (VST3)
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; If FL Studio (or another host) has the plugin open, offer to close it instead of failing.
CloseApplications=yes
RestartApplications=no
OutputDir=..\dist\windows
OutputBaseFilename=SpectralDimension-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=auto

[Languages]
Name: "french";  MessagesFile: "compiler:Languages\French.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
french.WelcomeLabel2=Spectral Dimension (reverb créative expérimentale, VST3) va être installé sur votre ordinateur.%n%nFermez FL Studio (ou tout autre logiciel de musique) avant de continuer.
english.WelcomeLabel2=This will install Spectral Dimension (experimental creative reverb, VST3) on your computer.%n%nPlease close FL Studio (or any other music software) before continuing.

[InstallDelete]
; Always install a clean bundle.
Type: filesandordirs; Name: "{commoncf64}\VST3\{#BundleName}"

[Files]
Source: "{#Vst3Bundle}\*"; DestDir: "{app}\{#BundleName}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\docs\MANUEL.txt"; DestDir: "{commonpf64}\{#AppPublisher}\{#AppName}"; Flags: ignoreversion
Source: "..\THIRD-PARTY-LICENSES.txt"; DestDir: "{commonpf64}\{#AppPublisher}\{#AppName}"; Flags: ignoreversion
Source: "LISEZ-MOI.txt"; DestDir: "{commonpf64}\{#AppPublisher}\{#AppName}"; Flags: ignoreversion isreadme

[UninstallDelete]
Type: dirifempty; Name: "{commonpf64}\{#AppPublisher}\{#AppName}"
Type: dirifempty; Name: "{commonpf64}\{#AppPublisher}"
