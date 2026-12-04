; 大橘桌面宠物 · 安装包脚本（Inno Setup 7）
; 为所有用户安装 → 默认 C:\DesktopPet；仅为我安装 → 默认 用户目录\DesktopPet（向导里都能改）
; 内核打包开关 IncludeRuntime：
;   1 = 完整包，把 dist\WebView2Runtime（原始 703MB / 压后约 241MB）打进去，装完不依赖系统 WebView2
;   0 = 轻量包，只装本体（约 5MB 级），浏览器首启用系统 WebView2，没有则引导在线安装
; 编译：ISCC.exe /DIncludeRuntime=0 DajuSetup.iss

#define MyAppName "大橘桌面宠物"
#define MyAppVersion "Daju_1"
#define MyAppExe "Daju.exe"
#define MyAppId "{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}"

; 构建根目录：默认本机 C:\DesktopPet；别的机器上编译用 /DSrcRoot=<你的路径> 覆盖
#ifndef SrcRoot
#define SrcRoot "C:\DesktopPet"
#endif

; 是否把 WebView2 固定版内核打进包（默认 1 = 完整包）
; 注意：ISCC 的 /D 值是字符串，"0" 在 #if 里是“非空即真”，必须写成 == "0" 比较
#ifndef IncludeRuntime
#define IncludeRuntime "1"
#endif

#if IncludeRuntime == "0"
#define MyOutName "大橘桌面宠物_安装包_轻量版_Daju_1"
#else
#define MyOutName "大橘桌面宠物_安装包_Daju_1"
#endif

[Setup]
AppId={#MyAppId}
AppName={#MyAppName}
AppVersion=Daju_1
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher=大橘
DefaultDirName={code:GetDefaultDir}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=no
AllowNoIcons=yes
UninstallDisplayName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExe}
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
Compression=lzma2/normal
SolidCompression=yes
OutputDir={#SrcRoot}\大橘附件\安装包
OutputBaseFilename={#MyOutName}
SetupIconFile={#SrcRoot}\assets\daju.ico
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion=10.0.30.1
VersionInfoDescription={#MyAppName} 安装程序
VersionInfoCompany=大橘
VersionInfoProductName={#MyAppName}
AppMutex=Local\DajuDesktopPet_Singleton
; build29.9：改为开源 —— 源码 MIT，安装时展示 LICENSE（含素材范围说明），不再使用独立 EULA
LicenseFile={#SrcRoot}\installer\LICENSE.txt

[Languages]
Name: "chs"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务："; Flags: checkedonce

[Files]
Source: "{#SrcRoot}\dist\{#MyAppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SrcRoot}\dist\daju_browser.ico"; DestDir: "{app}"; Flags: ignoreversion
#if IncludeRuntime != "0"
Source: "{#SrcRoot}\dist\WebView2Runtime\*"; DestDir: "{app}\WebView2Runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; WorkingDir: "{app}"; Comment: "桌面萌宠 + 内置浏览器（自带内核）"
Name: "{group}\大橘浏览器"; Filename: "{app}\{#MyAppExe}"; Parameters: "--browse"; WorkingDir: "{app}"; IconFilename: "{app}\daju_browser.ico"; Comment: "大橘浏览器（独立图标）"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"; Comment: "从控制面板或这里都能卸载"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{autodesktop}\大橘浏览器"; Filename: "{app}\{#MyAppExe}"; Parameters: "--browse"; WorkingDir: "{app}"; IconFilename: "{app}\daju_browser.ico"; Tasks: desktopicon; Comment: "直接打开大橘浏览器"

[Registry]
; App Paths：Win+R 输入 Daju 即可启动
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#MyAppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExe}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#MyAppExe}"; ValueType: string; ValueName: "Path"; ValueData: "{app}"; Flags: uninsdeletekey
; 控制面板「应用和功能」条目补全（Inno 已写基础项，这里补齐可见字段）
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: string; ValueName: "DisplayName"; ValueData: "{#MyAppName}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: string; ValueName: "DisplayVersion"; ValueData: "{#MyAppVersion}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: string; ValueName: "Publisher"; ValueData: "大橘"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: string; ValueName: "DisplayIcon"; ValueData: "{app}\{#MyAppExe}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: string; ValueName: "InstallLocation"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: dword; ValueName: "NoModify"; ValueData: "1"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{A7F3C21B-9D4E-4C6A-8B52-3E1D0F9C7A11}_is1"; ValueType: dword; ValueName: "NoRepair"; ValueData: "1"; Flags: uninsdeletevalue
; 自有安装记录
Root: HKA; Subkey: "Software\大橘桌面宠物"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\大橘桌面宠物"; ValueType: string; ValueName: "Version"; ValueData: "{#MyAppVersion}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#MyAppExe}"; Description: "立即启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\WebView2Runtime"
Type: dirifempty; Name: "{app}"
Type: dirifempty; Name: "{group}"

[Code]
var
  GDeleteUserData: Boolean;

{ 默认安装目录：为所有用户装 → C:\DesktopPet（机器级，所有账号共用一份）；
  仅为我装 → 当前用户目录下的 DesktopPet。向导里都可以再改。 }
function GetDefaultDir(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := 'C:\DesktopPet'
  else
    Result := ExpandConstant('{%USERPROFILE}') + '\DesktopPet';
end;

function DeleteDataSwitchPresent(): Boolean;
var
  i: Integer;
begin
  Result := False;
  for i := 1 to ParamCount do
    if Uppercase(ParamStr(i)) = '/DELETEUSERDATA' then
    begin
      Result := True;
      Exit;
    end;
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
end;

{ 卸载开始时先问一句：用户数据留还是删。默认留，选了就能接着用。 }
function InitializeUninstall(): Boolean;
var
  R: Integer;
  AppDataDir: String;
  PetDir: String;
begin
  Result := True;
  GDeleteUserData := False;

  AppDataDir := ExpandConstant('{app}') + '\data';
  PetDir := ExpandConstant('{localappdata}') + '\DajuPet';

  { 静默卸载不弹窗：默认保留数据，只有显式带 /DELETEUSERDATA 才清空 }
  if UninstallSilent() then
  begin
    GDeleteUserData := DeleteDataSwitchPresent();
    Exit;
  end;

  R := TaskDialogMsgBox(
    '卸载 大橘桌面宠物 —— 用户数据怎么处理？',
    '番茄钟进度、便签、剪贴板历史、AI 接口与浏览器设置都保存在本机：' + #13#10 +
    '  ' + AppDataDir + #13#10 +
    '  ' + PetDir + #13#10 + #13#10 +
    '保留数据并卸载：以后重新安装大橘，番茄钟进度、便签这些会自动接着用。' + #13#10 +
    '清除数据并卸载：彻底清空，重装后从零开始。' + #13#10 + #13#10 +
    '提示：如果大橘还在运行，请先在托盘右键退出，否则部分文件可能删不掉。',
    mbConfirmation, MB_YESNOCANCEL, ['保留数据并卸载（推荐）',
      '清除数据并卸载',
      '取消卸载'], IDYES);

  case R of
    IDYES: GDeleteUserData := False;
    IDNO: GDeleteUserData := True;
    IDCANCEL: Result := False;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and GDeleteUserData then
  begin
    DelTree(ExpandConstant('{app}\data'), True, True, True);
    DelTree(ExpandConstant('{localappdata}\DajuPet'), True, True, True);
  end;
end;







