; Mycelium's Windows installer: the VST3 and nothing else (mycelium P §4.3).
;   ISCC.exe /DVersion=<x.y.z> /DVst3=<path to Mycelium.vst3> /DLicense=<LICENSE> mycelium.iss
; tools/build-win.sh runs it, under Wine. Unsigned: SmartScreen warns once.

#ifndef Version
#define Version "0.0.0"
#endif

[Setup]
AppId={{2584C963-9B3D-45E9-A1B5-E22F601C4CA3}
AppName=Mycelium
AppVersion={#Version}
AppVerName=Mycelium {#Version}
AppPublisher=Mycelium
AppComments=mycelium's VST3, a fork of PluginCollider (GPL-3): plays mycelium's Ableton exports
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputBaseFilename=Mycelium-{#Version}-win-x64-setup
#ifdef License
LicenseFile={#License}
#endif
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Mycelium {#Version} (VST3)
UninstallFilesDir={commonappdata}\Mycelium\uninstall
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.vst3

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Vst3}\*"; DestDir: "{commoncf64}\VST3\Mycelium.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion

[Messages]
FinishedLabel=Mycelium is installed in [name] your VST3 folder. In Live's Settings, under Plug-Ins, turn on "Use VST3 Plug-in System Folders" and rescan.
