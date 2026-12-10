; SPDX-License-Identifier: GPL-2.0-or-later
; GOYO LIVE STUDIO 윈도우 설치 파일 (Inno Setup 7)
; scripts/make-installer-windows.ps1 가 버전 · 배포 폴더 · VC++ 런타임 경로를 넘겨 준다:
;   ISCC /DAppVersion=0.8.1 /DDistDir=...\dist\Release /DVcRedist=...\vc_redist.x64.exe /DOutDir=... goyo.iss

#ifndef AppVersion
  #error AppVersion이 필요합니다
#endif
#ifndef DistDir
  #error DistDir이 필요합니다
#endif
#ifndef VcRedist
  #error VcRedist가 필요합니다
#endif
#ifndef OutDir
  #define OutDir "."
#endif

#define AppName "GOYO LIVE STUDIO"
#define AppExe "GoyoLiveStudio.exe"

[Setup]
; 이 값은 바꾸지 말 것: 업데이트 설치 · 제거가 같은 프로그램으로 알아보는 열쇠
AppId={{DE123AAC-DC16-499C-BE6F-FD60EEE285DD}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=GOYO
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\GOYO Live Studio
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
LicenseFile={#SourcePath}\..\..\COPYING
OutputDir={#OutDir}
OutputBaseFilename=GOYO-Live-Studio-Setup-{#AppVersion}
SetupIconFile={#SourcePath}\..\..\resources\windows\goyo.ico
UninstallDisplayIcon={app}\bin\64bit\{#AppExe}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
; 실행 중이면 닫고 설치 (업데이트할 때)
CloseApplications=yes
; 앱의 자동 업데이트가 /UPDATE=1로 부를 때는 아래 [Run]이 다시 띄우므로, 설치기가 따로 다시 띄우지 않게
RestartApplications=no

[Languages]
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; 배포 폴더(rundir 구조: bin\64bit · core · data · licenses)를 그대로
Source: "{#DistDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#VcRedist}"; DestDir: "{tmp}"; DestName: "vc_redist.x64.exe"; Flags: deleteafterinstall; Check: NeedsVcRedist

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\bin\64bit\{#AppExe}"; WorkingDir: "{app}\bin\64bit"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\bin\64bit\{#AppExe}"; WorkingDir: "{app}\bin\64bit"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Microsoft Visual C++ 런타임 설치 중..."; Flags: waituntilterminated; Check: NeedsVcRedist
Filename: "{app}\bin\64bit\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; WorkingDir: "{app}\bin\64bit"; Flags: nowait postinstall skipifsilent
; 앱 안에서 업데이트했을 때(/VERYSILENT /UPDATE=1): 설치가 끝나면 앱을 다시 띄운다
Filename: "{app}\bin\64bit\{#AppExe}"; WorkingDir: "{app}\bin\64bit"; Flags: nowait runasoriginaluser skipifnotsilent; Check: IsUpdate

[Code]
function IsUpdate: Boolean;
begin
  Result := ExpandConstant('{param:UPDATE|0}') = '1';
end;

// VC++ 2015-2022 런타임(x64)이 14.40 이상으로 이미 있으면 설치를 건너뛴다
function NeedsVcRedist: Boolean;
var
  Installed, Major, Minor: Cardinal;
begin
  Result := True;
  if RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Installed', Installed) and (Installed = 1) and
     RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Major', Major) and
     RegQueryDWordValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Minor', Minor) then
    Result := (Major < 14) or ((Major = 14) and (Minor < 40));
end;
