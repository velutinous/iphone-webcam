; Inno Setup script for Velvet (Inno Setup 6.3+).
; Built per architecture by package.ps1:
;   ISCC.exe /DArch=x64 /DAppVersion=1.2.3 /DSourceDir=..\build\x64\app Velvet.iss

#ifndef Arch
  #define Arch "x64"
#endif
#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\" + Arch + "\app"
#endif
#ifndef OutputDir
  #define OutputDir "..\build\dist"
#endif
#ifndef RepoUrl
  #define RepoUrl "https://github.com/velutinous/iphone-webcam"
#endif

[Setup]
AppId={{E14178AA-EB47-412C-8E41-629623E966E9}
AppName=Velvet
AppVersion={#AppVersion}
AppVerName=Velvet {#AppVersion}
AppPublisher=Velvet contributors
AppPublisherURL={#RepoUrl}
AppSupportURL={#RepoUrl}/issues
AppUpdatesURL={#RepoUrl}/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\Velvet
DefaultGroupName=Velvet
DisableProgramGroupPage=yes
LicenseFile=..\..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=Velvet-Setup-{#AppVersion}-{#Arch}
SetupIconFile=..\desktop\Assets\AppIcon.ico
UninstallDisplayIcon={app}\Velvet.exe
UninstallDisplayName=Velvet
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
; The virtual camera API (MFCreateVirtualCamera) requires Windows 11.
MinVersion=10.0.22000
; The camera DLL is loaded by the native Frame Server service, so its architecture must match
; the OS exactly (an x64 DLL can't be used on ARM64 Windows, even with emulation).
#if Arch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
#endif
; Ask the user to exit the running app (it holds this mutex) before files are replaced.
AppMutex=Velvet.Desktop.SingleInstance
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "autostart"; Description: "Start Velvet with Windows (in the system tray)"; GroupDescription: "Startup:"; Flags: unchecked

[InstallDelete]
; Leftovers from updates performed while the Frame Server had the old camera DLL loaded.
Type: files; Name: "{app}\VelvetSource.dll.old-*"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "VelvetSource.dll,*.pdb,install.ps1,uninstall.ps1"; Flags: ignoreversion recursesubdirs createallsubdirs
; regserver runs DllRegisterServer (and DllUnregisterServer on uninstall).
Source: "{#SourceDir}\VelvetSource.dll"; DestDir: "{app}"; Flags: ignoreversion regserver uninsrestartdelete

[Icons]
Name: "{autoprograms}\Velvet"; Filename: "{app}\Velvet.exe"
Name: "{autodesktop}\Velvet"; Filename: "{app}\Velvet.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Velvet"; ValueData: """{app}\Velvet.exe"" --minimized"; Tasks: autostart

[Run]
Filename: "{app}\Velvet.exe"; Description: "{cm:LaunchProgram,Velvet}"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Dll: String;
begin
  Result := '';
  // The Frame Server keeps the camera DLL loaded while (or shortly after) an app uses the camera.
  // A loaded DLL can't be overwritten but can be renamed, so move it aside instead of failing.
  Dll := ExpandConstant('{app}\VelvetSource.dll');
  if FileExists(Dll) and not DeleteFile(Dll) then
    RenameFile(Dll, Dll + '.old-' + GetDateTimeString('yyyymmddhhnnss', #0, #0));
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  // The Windows Camera Frame Server keeps a loaded camera DLL in memory until it restarts. Stop it
  // so the next app that opens a camera uses the new DLL (Windows starts the service on demand).
  if CurStep = ssPostInstall then
    Exec(ExpandConstant('{sys}\sc.exe'), 'stop FrameServer', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
begin
  // Unload the camera DLL so it can be deleted.
  if CurUninstallStep = usUninstall then
    Exec(ExpandConstant('{sys}\sc.exe'), 'stop FrameServer', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  // "Start with Windows" may also have been enabled from inside the app.
  if CurUninstallStep = usPostUninstall then
    RegDeleteValue(HKEY_CURRENT_USER, RunKey, 'Velvet');
end;
