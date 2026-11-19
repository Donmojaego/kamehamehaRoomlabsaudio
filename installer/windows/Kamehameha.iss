; Installeur Windows de Kaméhaméha (Inno Setup 6)
; Compilé automatiquement par GitHub Actions :
;   iscc /DAppVersion=0.1.0 /DBuildDir=..\..\build\Kamehameha_artefacts\Release Kamehameha.iss

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef BuildDir
  #define BuildDir "..\..\build\Kamehameha_artefacts\Release"
#endif

[Setup]
AppId={{4B8E2D17-9A63-4C1F-B2E5-6D0F3A9C7E21}
AppName=Kaméhaméha
AppVersion={#AppVersion}
AppPublisher=Room Labs Audio
AppPublisherURL=https://7throomacademy.fr
AppCopyright=© 2026 Room Labs Audio
DefaultDirName={autopf}\Room Labs\Kamehameha
DisableDirPage=yes
DefaultGroupName=Room Labs Audio\Kaméhaméha
DisableProgramGroupPage=yes
UninstallFilesDir={app}\Uninstall
OutputDir=output
OutputBaseFilename=Kamehameha-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Sans droits administrateur : installation pour l'utilisateur seul (PC de travail, poste géré).
; Avec droits : choix « pour tous les utilisateurs ».
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
WizardStyle=modern
SetupLogging=yes
CloseApplications=yes
UninstallDisplayName=Kaméhaméha (Room Labs Audio)
VersionInfoVersion={#AppVersion}
VersionInfoCompany=Room Labs Audio

[Languages]
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"

[Types]
Name: "complet"; Description: "Installation complète"
Name: "perso"; Description: "Installation personnalisée"; Flags: iscustom

[Components]
Name: "vst3"; Description: "Plugin VST3 (FL Studio, Ableton Live…)"; Types: complet perso; Flags: fixed
Name: "standalone"; Description: "Application autonome (sans DAW)"; Types: complet perso
Name: "docs"; Description: "Documentation"; Types: complet perso; Flags: fixed

[Files]
; Le plugin va dans le dossier VST3 standard, scanné automatiquement par FL Studio
Source: "{#BuildDir}\VST3\Kamehameha.vst3\*"; DestDir: "{autocf64}\VST3\Kamehameha.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\Standalone\Kamehameha.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "..\..\docs\LISEZ-MOI.txt"; DestDir: "{app}\Documentation"; Components: docs; Flags: ignoreversion isreadme

[Icons]
Name: "{group}\Kaméhaméha (autonome)"; Filename: "{app}\Kamehameha.exe"; Components: standalone
Name: "{group}\Mes presets Kaméhaméha"; Filename: "{userdocs}\Room Labs\Kamehameha\presets\kamehameha"
Name: "{group}\Désinstaller Kaméhaméha"; Filename: "{uninstallexe}"

[UninstallDelete]
Type: filesandordirs; Name: "{autocf64}\VST3\Kamehameha.vst3"

[Code]
// L'interface utilise WebView2, déjà présent sur Windows 10/11 à jour.
function WebView2Installed(): Boolean;
var v: String;
begin
  Result := RegQueryStringValue(HKLM, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', v) and (v <> '') and (v <> '0.0.0.0');
  if not Result then
    Result := RegQueryStringValue(HKCU, 'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', v) and (v <> '') and (v <> '0.0.0.0');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and (not IsAdminInstallMode()) then
    MsgBox('Kaméhaméha est installé pour ton compte seulement.' + #13#10 + #13#10 +
           'Le plugin VST3 se trouve dans :' + #13#10 + ExpandConstant('{autocf64}\VST3') + #13#10 + #13#10 +
           'Dans FL Studio : Options > Manage plugins > Plugin search paths, ajoute ce dossier, ' +
           'puis « Find installed plugins ». Kamehameha apparaît dans les générateurs.',
           mbInformation, MB_OK);
  if (CurStep = ssPostInstall) and (not WebView2Installed()) then
    MsgBox('Kaméhaméha est installé.' + #13#10 + #13#10 +
           'Le composant Microsoft WebView2 (qui affiche l''interface) n''a pas été détecté. ' +
           'Il est normalement déjà présent sur Windows 10 et 11 à jour. ' +
           'Si l''interface reste blanche, installez « Microsoft Edge WebView2 Runtime » depuis le site de Microsoft.',
           mbInformation, MB_OK);
end;
