; =====================================================================
;  Installeur Windows de Kaméhaméha — Room Labs Audio (Inno Setup 6)
;  Base de référence pour toutes les versions suivantes.
;
;  Ce que fait l'installeur, sans rien à copier à la main :
;   1. pose le plugin VST3 (instrument) dans le dossier standard
;      C:\Program Files\Common Files\VST3\Kamehameha.vst3
;      → FL Studio, Ableton, Cubase… le trouvent tout seuls ;
;   2. retire les anciennes copies mal placées (versions précédentes) ;
;   3. ajoute « Kaméhaméha » dans le menu Démarrer et dans
;      « Applications installées » (désinstallation propre) ;
;   4. en option : l'application autonome (pour tester sans DAW).
;
;  Compilé automatiquement par GitHub Actions :
;   iscc /DAppVersion=x.y.z /DBuildDir=..\..\build\Kamehameha_artefacts\Release Kamehameha.iss
; =====================================================================

#ifndef AppVersion
  #define AppVersion "0.1.2"
#endif
#ifndef BuildDir
  #define BuildDir "..\..\build\Kamehameha_artefacts\Release"
#endif

[Setup]
AppId={{4B8E2D17-9A63-4C1F-B2E5-6D0F3A9C7E21}
AppName=Kaméhaméha
AppVersion={#AppVersion}
AppVerName=Kaméhaméha {#AppVersion} (VST3 instrument)
AppPublisher=Room Labs Audio
AppPublisherURL=https://roomlabsaudio.com/
; Licence d'utilisation : page « J'accepte » obligatoire avant l'installation
LicenseFile=..\..\docs\LICENCE.txt
AppCopyright=© 2026 Room Labs Audio
; Le plugin doit aller dans Program Files\Common Files\VST3 : droits administrateur demandés (fenêtre « Oui » de Windows)
PrivilegesRequired=admin
DefaultDirName={commonpf64}\Room Labs\Kamehameha
DisableDirPage=yes
DefaultGroupName=Room Labs Audio\Kaméhaméha
DisableProgramGroupPage=yes
UninstallFilesDir={app}\Uninstall
UninstallDisplayName=Kaméhaméha {#AppVersion} — VST3 (Room Labs Audio)
UninstallDisplayIcon={app}\Kamehameha.ico
SetupIconFile=Kamehameha.ico
WizardImageFile=wizard_large.bmp
WizardSmallImageFile=wizard_small.bmp
OutputDir=output
OutputBaseFilename=Installer-Kamehameha-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupLogging=yes
CloseApplications=yes
VersionInfoVersion={#AppVersion}
VersionInfoCompany=Room Labs Audio
VersionInfoDescription=Installeur Kaméhaméha (plugin VST3 instrument)

[Languages]
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"

[Messages]
fr.WelcomeLabel2=Ce programme installe le plugin instrument Kaméhaméha {#AppVersion} (VST3) de Room Labs Audio.%n%nLe plugin est placé automatiquement dans le dossier VST3 de Windows :%nC:\Program Files\Common Files\VST3%n%nFL Studio le trouvera tout seul. Ferme FL Studio avant de continuer.
fr.FinishedLabel=Kaméhaméha est installé.%n%nDans FL Studio : Options > Manage plugins > « Find installed plugins ». Kamehameha apparaît dans les générateurs (instruments) : Add > Kamehameha.

[Types]
Name: "complet"; Description: "Plugin VST3 + application autonome"
Name: "plugin"; Description: "Plugin VST3 seulement"
Name: "perso"; Description: "Personnalisée"; Flags: iscustom

[Components]
Name: "vst3"; Description: "Plugin VST3 instrument (FL Studio, Ableton Live, Cubase…)"; Types: complet plugin perso; Flags: fixed
Name: "standalone"; Description: "Application autonome (tester sans logiciel de musique)"; Types: complet

[Files]
; 1) Le plugin, au bon endroit, automatiquement
Source: "{#BuildDir}\VST3\Kamehameha.vst3\*"; DestDir: "{commoncf64}\VST3\Kamehameha.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\Standalone\Kamehameha.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "Kamehameha.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\docs\LISEZ-MOI.txt"; DestDir: "{app}\Documentation"; Flags: ignoreversion
Source: "..\..\docs\LICENCE.txt"; DestDir: "{app}\Documentation"; Flags: ignoreversion

[InstallDelete]
; 2) anciennes copies au mauvais endroit (installation « pour moi seulement » de la 0.1.1)
Type: filesandordirs; Name: "{localappdata}\Programs\Common\VST3\Kamehameha.vst3"

[Dirs]
Name: "{userdocs}\Room Labs\Kamehameha\presets\kamehameha"

[Icons]
Name: "{group}\Kaméhaméha (application autonome)"; Filename: "{app}\Kamehameha.exe"; IconFilename: "{app}\Kamehameha.ico"; Components: standalone
Name: "{group}\Mes presets Kaméhaméha"; Filename: "{userdocs}\Room Labs\Kamehameha\presets\kamehameha"
Name: "{group}\Dossier du plugin VST3"; Filename: "{commoncf64}\VST3"
Name: "{group}\Mode d'emploi"; Filename: "{app}\Documentation\LISEZ-MOI.txt"
Name: "{group}\Licence d'utilisation"; Filename: "{app}\Documentation\LICENCE.txt"
Name: "{group}\Désinstaller Kaméhaméha"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\Documentation\LISEZ-MOI.txt"; Description: "Lire le mode d'emploi"; Flags: postinstall shellexec skipifsilent unchecked

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Kamehameha.vst3"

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
  if CurStep = ssPostInstall then
  begin
    // contrôle : le plugin est bien en place
    if not FileExists(ExpandConstant('{commoncf64}\VST3\Kamehameha.vst3\Contents\x86_64-win\Kamehameha.vst3')) then
      MsgBox('Attention : le plugin VST3 n''a pas pu être copié dans ' + ExpandConstant('{commoncf64}\VST3') + '.' + #13#10 +
             'Relance l''installeur et réponds « Oui » quand Windows demande l''autorisation.', mbError, MB_OK);
    if not WebView2Installed() then
      MsgBox('Le composant Microsoft WebView2 (qui affiche l''interface) n''a pas été détecté. ' +
             'Il est normalement présent sur Windows 10 et 11 à jour. ' +
             'Si l''interface du plugin reste blanche, installe « Microsoft Edge WebView2 Runtime » depuis le site de Microsoft.',
             mbInformation, MB_OK);
  end;
end;
