; 大橘桌面宠物 T 版 · 安装包脚本（Inno Setup 7）
; T 版 = 精简稳定线：不含浏览器 / AI / 保险箱，只留宠物本体
; 与主线安装包完全独立：AppId、安装目录、互斥名、用户数据目录、卸载项全部不同，
; 两个版本可以同时装在同一台机器上，互不覆盖。

#define MyAppName "大橘桌面宠物 T 版本"
#define MyAppVersion "9.0 build29.9T"
#define MyAppExe "DajuT.exe"
#define MyAppId "{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}"

; 构建根目录：默认本机 C:\DesktopPetT；别的机器上编译用 /DTSrcRoot=<你的路径> 覆盖
#ifndef TSrcRoot
#define TSrcRoot "C:\DesktopPetT"
#endif

[Setup]
AppId={#MyAppId}
AppName={#MyAppName}
AppVersion=9.0 build29.9T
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
OutputDir={#TSrcRoot}\大橘附件\安装包
OutputBaseFilename=大橘桌面宠物_T版_安装包_v9.0_build29.9T
SetupIconFile={#TSrcRoot}\assets\daju.ico
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
VersionInfoVersion=9.0.29.8
VersionInfoDescription={#MyAppName} 安装程序
VersionInfoCompany=大橘
VersionInfoProductName={#MyAppName}
AppMutex=Local\DajuDesktopPetT_Singleton
; build29.9：改为开源 —— 源码 MIT，安装时展示 LICENSE（含素材范围说明），不再使用独立 EULA
LicenseFile={#TSrcRoot}\installer\LICENSE.txt

[Languages]
Name: "chs"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务："; Flags: checkedonce

[Files]
Source: "{#TSrcRoot}\dist\{#MyAppExe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; WorkingDir: "{app}"; Comment: "桌面萌宠 T 版（精简稳定线）"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"; Comment: "从控制面板或这里都能卸载"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
; App Paths：Win+R 输入 DajuT 即可启动（与主线的 Daju 并存）
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#MyAppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExe}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#MyAppExe}"; ValueType: string; ValueName: "Path"; ValueData: "{app}"; Flags: uninsdeletekey
; 控制面板「应用和功能」条目补全
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: string; ValueName: "DisplayName"; ValueData: "{#MyAppName}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: string; ValueName: "DisplayVersion"; ValueData: "{#MyAppVersion}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: string; ValueName: "Publisher"; ValueData: "大橘"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: string; ValueName: "DisplayIcon"; ValueData: "{app}\{#MyAppExe}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: string; ValueName: "InstallLocation"; ValueData: "{app}"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: dword; ValueName: "NoModify"; ValueData: "1"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Uninstall\{{B9E4D72C-1A35-4F80-9C64-7D2E5A8B3F21}_is1"; ValueType: dword; ValueName: "NoRepair"; ValueData: "1"; Flags: uninsdeletevalue
; 自有安装记录（与主线分开的键）
Root: HKA; Subkey: "Software\大橘桌面宠物T"; ValueType: string; ValueName: "InstallPath"; ValueData: "{app}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\大橘桌面宠物T"; ValueType: string; ValueName: "Version"; ValueData: "{#MyAppVersion}"; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#MyAppExe}"; Description: "立即启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: dirifempty; Name: "{app}"
Type: dirifempty; Name: "{group}"

[Code]
var
  GDeleteUserData: Boolean;

{ 不重名防护：控制面板显示名若已被别的程序占用，自动追加（2）（3）… 直到不重复。
  自己的 AppId 键会被跳过，所以同一版本重装 / 覆盖安装不会给自己加后缀。 }
function DisplayNameTakenElsewhere(const Name: String): Boolean;
var
  Hives: array[0..1] of Integer;
  SubKeys: TArrayOfString;
  i, j: Integer;
  V, OwnKey, Base: String;
begin
  Result := False;
  OwnKey := '{#MyAppId}' + '_is1';
  { AppId 定义值以双花括号开头，代码段展开时不做转义，这里还原成真正的键名 }
  StringChangeEx(OwnKey, '{{', '{', True);
  Base := 'Software\Microsoft\Windows\CurrentVersion\Uninstall';
  Hives[0] := HKEY_CURRENT_USER;
  Hives[1] := HKEY_LOCAL_MACHINE;
  for j := 0 to 1 do
  begin
    if not RegGetSubkeyNames(Hives[j], Base, SubKeys) then
      Continue;
    for i := 0 to GetArrayLength(SubKeys) - 1 do
    begin
      if CompareText(SubKeys[i], OwnKey) = 0 then
        Continue;
      if RegQueryStringValue(Hives[j], Base + '\' + SubKeys[i], 'DisplayName', V) then
        if CompareText(V, Name) = 0 then
        begin
          Result := True;
          Exit;
        end;
    end;
  end;
end;

function UniqueDisplayName: String;
var
  BaseName: String;
  n: Integer;
begin
  BaseName := '{#MyAppName}';
  Result := BaseName;
  n := 2;
  while DisplayNameTakenElsewhere(Result) and (n <= 30) do
  begin
    Result := BaseName + '（' + IntToStr(n) + '）';
    n := n + 1;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  RootKey: Integer;
  Sub: String;
begin
  if CurStep = ssPostInstall then
  begin
    if IsAdminInstallMode then
      RootKey := HKEY_LOCAL_MACHINE
    else
      RootKey := HKEY_CURRENT_USER;
    Sub := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + '{#MyAppId}' + '_is1';
    StringChangeEx(Sub, '{{', '{', True);
    RegWriteStringValue(RootKey, Sub, 'DisplayName', UniqueDisplayName);
  end;
end;

{ 默认安装目录：为所有用户装 → C:\DesktopPetT；仅为我装 → 用户目录下的 DesktopPetT }
function GetDefaultDir(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := 'C:\DesktopPetT'
  else
    Result := ExpandConstant('{%USERPROFILE}') + '\DesktopPetT';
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

{ 卸载前询问：T 版的宠物状态（好感度、番茄钟、便签、剪贴板、日历）都在注册表与本目录 data 里 }
function InitializeUninstall(): Boolean;
var
  R: Integer;
  AppDataDir: String;
  PetRegKey: String;
begin
  Result := True;
  GDeleteUserData := False;

  AppDataDir := ExpandConstant('{app}') + '\data';
  PetRegKey := 'HKEY_CURRENT_USER\Software\DajuPetT';

  if UninstallSilent() then
  begin
    GDeleteUserData := DeleteDataSwitchPresent();
    Exit;
  end;

  R := TaskDialogMsgBox(
    '卸载 大橘桌面宠物 T 版本 —— 用户数据怎么处理？',
    '好感度、番茄钟进度、便签、剪贴板历史、日历都保存在本机：' + #13#10 +
    '  ' + AppDataDir + #13#10 +
    '  注册表 ' + PetRegKey + #13#10 + #13#10 +
    '保留数据并卸载：以后重新安装 T 版，这些进度会自动接着用。' + #13#10 +
    '清除数据并卸载：彻底清空，重装后从零开始。' + #13#10 + #13#10 +
    '注意：只清理 T 版自己的数据，主线「大橘桌面宠物」的数据不受影响。' + #13#10 +
    '如果 T 版还在运行，请先在托盘右键退出，否则部分文件可能删不掉。',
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
    RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER, 'Software\DajuPetT');
    DelTree(ExpandConstant('{localappdata}\DajuPetT'), True, True, True);
  end;
end;