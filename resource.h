#ifndef RESOURCE_H
#define RESOURCE_H

// 图标
#define IDI_APPICON   100
#define IDI_HOUSEICON 109
#define IDI_BROWSERICON 110

// PNG 素材 (RCDATA)
#define IDR_IDLE0    101
#define IDR_IDLE1    102
#define IDR_HAPPY    103
#define IDR_WALK0    104
#define IDR_WALK1    105
#define IDR_WALK2    106
#define IDR_WALK3    107

// 声音 (RCDATA: WAV)
#define IDR_MEOW     108

// 坐下动画中间帧
#define IDR_SQUAT0   110
#define IDR_SQUAT1   111
#define IDR_SQUAT2   112

// build29.3：抚摸反应新增帧 + 呼噜音效
#define IDR_PET0     113
#define IDR_PET1     114
#define IDR_PURR     115

// build29.3（3.3 拖拽物理感）：悬挂帧
#define IDR_PET2     116

// 菜单
#define IDM_TOGGLE_WALK   200
#define IDM_SMALL         201
#define IDM_MEDIUM        202
#define IDM_LARGE         203
#define IDM_EXIT          204
#define IDM_TASKBAR_ONLY  205
#define IDM_FREE_RANDOM   206
#define IDM_RESET_ALL     207
#define IDM_HOME          208
#define IDM_ALARM         209
#define IDM_CALENDAR      210
#define IDM_NOTEBOOK      211
#define IDM_FEED          212
#define IDM_FEED_FILE     213
#define IDM_RESOURCE      214
#define IDM_WEATHER       215
#define IDM_TOMATO        216
#define IDM_TODO          217

// 设置面板控件 (大橘的家)
#define IDC_SIZE_SMALL    1001
#define IDC_SIZE_MEDIUM   1002
#define IDC_SIZE_LARGE    1003
#define IDC_BEHAV_FREE    1004
#define IDC_BEHAV_TASKBAR 1005
#define IDC_HOME_OK       1006
#define IDC_HOME_CLOSE    1007
#define IDC_HOME_FEED     1008
#define IDC_HOME_AUTOSTART 1009
#define IDC_HOME_FEEDEAT  1010
#define IDC_HOME_AUTOMEOW 1011
#define IDC_HOME_SILENT   1012
#define IDC_HOME_SITREMIND 1013
#define IDC_HOME_WATER    1014
#define IDC_HOME_ALARM    1008

// 日历面板控件
#define IDC_CAL_TITLE     1010
#define IDC_CAL_PREVY     1011
#define IDC_CAL_PREVM     1012
#define IDC_CAL_NEXTM     1013
#define IDC_CAL_NEXTY     1014
#define IDC_CAL_CLOSE     1015
#define IDC_CAL_NOTE      1016
#define IDC_CAL_SAVE      1017
#define IDC_CAL_NOTELBL   1018
#define IDC_CAL_ANNIV     1019

// 纪念日面板控件
#define IDC_ANNIV_MMDD    1024
#define IDC_ANNIV_TEXT    1025
#define IDC_ANNIV_ADD     1026
#define IDC_ANNIV_DEL     1027
#define IDC_ANNIV_CLOSE   1028
#define IDC_ANNIV_LIST    1029
#define IDC_ANNIV_PREV    1030    // 2026-11-10：纪念日列表翻页（超过 8 条原来第 9 条以后选不中也删不掉）
#define IDC_ANNIV_NEXT    1031

// 笔记本面板控件
#define IDC_NOTE_TEXT     1020
#define IDC_NOTE_SAVE     1021
#define IDC_NOTE_CLOSE    1022
#define IDC_MENU_CLOSE    1023

// 资源看护面板控件
#define IDC_RES_CPU       1030
#define IDC_RES_GPU       1031
#define IDC_RES_MEM       1032
#define IDC_RES_CDISK     1033
#define IDC_RES_NPU       1034
#define IDC_RES_CLOSE     1035

// 天气面板控件
#define IDC_WTH_REFRESH   1040
#define IDC_WTH_CLOSE     1041

// 大橘的家扩展开关（避开日历占用的 1015/1016）
#define IDC_HOME_WEATHERBAR 1042
#define IDC_HOME_STICKY     1043
#define IDC_HOME_HOTKEY     1047
#define IDC_HOME_CLEANDISK  1048
#define IDC_HOME_TODOMINI   1049
#define IDC_HOME_SAFEMODE   1071   // 大橘的家：手动安全模式开关（写入 CrashGuard\Manual）
#define IDC_HOME_TRAYMENU   1072   // build19：托盘左键行为（0=唤回本体，1=弹出大橘菜单）
#define IDC_HOME_BUBBLE_SHORT 1073 // build19：气泡停留短
#define IDC_HOME_BUBBLE_NORM  1074 // build19：气泡停留标准
#define IDC_HOME_BUBBLE_LONG  1075 // build19：气泡停留长
#define IDC_HOME_MEOW_LO    1076   // build19：喵叫音量小
#define IDC_HOME_MEOW_MID   1077   // build19：喵叫音量中
#define IDC_HOME_MEOW_HI    1078   // build19：喵叫音量大
#define IDC_HOME_MEMWARN    1079   // build19：内存告警气泡开关
#define IDC_HOME_QUIET      1080   // build19：夜间免打扰（安静时段不自动叫）
#define IDC_HOME_MAXTGL     1081   // build20：大橘的家 大/小 布局切换（最大化 <-> 最小化）
#define IDC_HOME_REMIND     1082   // build29.9：提醒浮框开关（右下角「提醒」小条能不能常驻）

// 剪贴板历史面板控件
#define IDC_CLIP_LIST     1044
#define IDC_CLIP_CLEAR    1045
#define IDC_CLIP_CLOSE    1046
#define IDC_CLIP_ROWBASE  1090   // build22：剪贴板每条记录一根小条按钮，点它即复制（1090~1097 共 8 条）
#define IDC_CLIP_ROWMAX   8
#define IDC_CLIP_PREV     1098   // build23：历史翻页（上一页 / 下一页）
#define IDC_CLIP_NEXT     1099
// build25：剪贴板升级（收藏置顶 / 关键词搜索 / 粘贴回前台窗口）
#define IDC_CLIP_SEARCH   1100
#define IDC_CLIP_FAV      1101
#define IDC_CLIP_PASTE    1102
#define IDC_CLIP_PAUSE    1103   // build25：暂停/恢复剪贴板记录
#define IDC_CLIP_PAUSE30  1104   // build26：暂停记录 30 分钟（到期自动恢复）
// build29.4：剪贴板图片（文字 / 图片两个页签 + 独立开关）
#define IDC_CLIP_IMGON     1105
#define IDC_CLIP_TAB_TEXT  1106
#define IDC_CLIP_TAB_IMG   1107
#define IDM_CLIPBOARD     218

// 大橘菜单 → 便签入口
#define IDM_STICKY        219

// 大橘菜单 → AI 对话入口
#define IDM_AI           220

// 大橘菜单 → 专注模式三档（自动 / 始终开启 / 始终关闭）
#define IDM_FOCUS        221

// 专注模式面板：三个档位单选 + 关闭
#define IDM_FOCUS_AUTO   222
#define IDM_FOCUS_ON     223
#define IDM_FOCUS_OFF    224
#define IDM_FOCUS_CLOSE  225
#define IDM_AFFECTION    226   // 大橘菜单：查看好感度（占原 AI 入口那一格）
#define IDM_OVERVIEW     230   // build26：大橘菜单 → 今日总览（一屏看今天要做什么）
#define IDM_IMPORT       231   // build26：大橘菜单 → 导入数据（选 zip → 校验版本 → 备份 → 覆盖/回滚）
#define IDC_OV_REFRESH   1120  // build26：今日总览面板（刷新 / 关闭 / 正文）
#define IDC_OV_CLOSE     1121
#define IDC_OV_BODY      1122  // 只用于绘制特判：多行正文按实测字宽自行断行

// 笔记本面板扩展控件（翻译 / 最大化）
#define IDC_NOTE_TRANSLATE 1050
#define IDC_NOTE_MAX       1051

// 便签历史面板控件
#define IDC_SH_CLOSE      1052
#define IDC_SH_LIST       1053
#define IDC_SH_CLEAR      1054

// AI 对话面板控件（build18：本地AI两态面板 + 附件发送）
// 配置态：检测本地AI / 保存 / 关闭 ；对话态：附件 / 输入 / 发送 / 清空 / 喵 / 重置 / 关闭
#define IDC_AI_ENGINE_CLOUD 1055   // 废弃（旧云端引擎，不再创建控件，保留 ID 防误引用）
#define IDC_AI_ENGINE_LOCAL 1056   // 废弃
#define IDC_AI_URL          1057   // 废弃
#define IDC_AI_KEY          1058   // 废弃
#define IDC_AI_MODEL        1059   // 废弃
#define IDC_AI_SAVE         1060    // 配置态：保存配置（检测到本地AI后）
#define IDC_AI_INPUT        1061    // 对话态：输入框
#define IDC_AI_SEND         1062    // 对话态：发送
#define IDC_AI_CLEAR        1063    // 对话态：清空
#define IDC_AI_CLOSE        1064    // 关闭
#define IDC_AI_REPLY        1065    // 对话态：回复区
#define IDC_AI_SPEAK        1066    // 对话态：喵一声
#define IDC_AI_DETECT       1067    // 配置态：检测本地AI服务
#define IDC_AI_ATTACH       1068    // 对话态：添加附件（图片/Word/Excel/文字）
#define IDC_AI_RESET        1069    // 对话态：重置AI配置（回到配置页）
#define IDC_AI_ATTACHLIST   1070
#define IDC_AI_AGENTPERM   1073    // 配置页：本地 Agent 权限设置入口
#define IDC_AI_LOCALM      1074    // 配置页：本地 AI 模型（Ollama / llama.cpp）
#define IDC_AI_DSAAPI      1075    // 配置页：DeepSeek API（云端接口配置）
#define IDC_AI_SWITCH      1180    // build26.6：AI 面板「换接口」——跳到多接口配置页，云端/本地随时切
#define IDC_SH_PREV         1071    // 2026-11-10：便签历史翻页（历史超过一屏时后面几条看不到）
#define IDC_SH_NEXT         1072

// 待办面板控件
#define IDC_TODO_HOUR     3001
#define IDC_TODO_MIN      3002
#define IDC_TODO_TEXT     3003
#define IDC_TODO_ONCE     3004
#define IDC_TODO_DAILY    3005
#define IDC_TODO_WEEKLY   3006
#define IDC_TODO_WORKDAY  3007
#define IDC_TODO_ADD      3008
#define IDC_TODO_DEL      3009
#define IDC_TODO_CLOSE    3010
#define IDC_TODO_LIST     3011
#define IDC_TODO_PREV     3012    // 2026-11-10：待办列表翻页（超过 7 条原来选不中也删不掉）
#define IDC_TODO_NEXT     3013

// 闹钟面板控件
#define IDC_AL_HOUR       2001
#define IDC_AL_MIN        2002
#define IDC_AL_TODAY      2003
#define IDC_AL_WEEKLY     2004
#define IDC_AL_WORKDAY    2005
#define IDC_AL_WD_WORK    2006
#define IDC_AL_WD_OFF     2007
#define IDC_AL_MON        2008
#define IDC_AL_TUE        2009
#define IDC_AL_WED        2010
#define IDC_AL_THU        2011
#define IDC_AL_FRI        2012
#define IDC_AL_SAT        2013
#define IDC_AL_SUN        2014
#define IDC_AL_OK         2015
#define IDC_AL_CANCEL     2016
#define IDC_AL_TOGGLE     2017    // build25：闹钟停用开关（原先只有保存/关闭，一旦保存就永久启用）

// 番茄钟面板控件（build25：25/45/60 三档 + 绑定待办 + 今日累计）
#define IDC_POMO_25       3101
#define IDC_POMO_45       3102
#define IDC_POMO_60       3103
#define IDC_POMO_TOGGLE   3104
#define IDC_POMO_CLOSE    3105
#define IDC_POMO_ROW0     3106
#define IDC_POMO_ROW1     3107
#define IDC_POMO_ROW2     3108
#define IDC_POMO_ROW3     3109
#define IDC_POMO_UNBIND   3110

// build25：今日小结与大橘口袋的菜单入口
#define IDM_SUMMARY       227
#define IDM_POCKET        228
#define IDM_EXPORT        229   // build25：导出备份（zip 打到另一块盘/文档目录）

// build25.5：大橘浏览器（Browser 模块由 browser.cpp 提供，本体只负责外壳与外观）
#define IDM_SILENT        233   // build29.4：大橘菜单 → 全局静音开关（已并入音量档，保留兼容）
#define IDM_VOLUME        235   // build29.5：大橘菜单 → 音量（点开小窗选档位）
#define IDC_VOL_ROW0      3210  // 音量小窗第 1 档：静音
#define IDC_VOL_ROW1      3211  // 小声
#define IDC_VOL_ROW2      3212  // 中等
#define IDC_VOL_ROW3      3213  // 大声
#define IDC_VOL_CLOSE     3214  // 关闭音量小窗
// build29.9+：人声播报（SAPI）小窗
#define IDM_VOICE         240   // 大橘菜单 → 人声播报（开关 + 音色设置入口）
#define IDC_VOICE_TOGGLE  3220  // 人声播报 开 / 关
#define IDC_VOICE_ROW0    3221  // 系统音色第 1 个（点击即选，自动试听）
#define IDC_VOICE_ROW1    3222
#define IDC_VOICE_ROW2    3223
#define IDC_VOICE_ROW3    3224
#define IDC_VOICE_ROW4    3225
#define IDC_VOICE_PITCH_LO 3226 // 音调：低 / 中 / 高
#define IDC_VOICE_PITCH_MID 3227
#define IDC_VOICE_PITCH_HI 3228
#define IDC_VOICE_RATE_LO 3229  // 语速：慢 / 中 / 快
#define IDC_VOICE_RATE_MID 3230
#define IDC_VOICE_RATE_HI 3231
#define IDC_VOICE_PREVIEW 3232  // 试听当前音色
#define IDC_VOICE_CLOSE   3233  // 关闭语音小窗
#define IDM_VOL0          236   // （保留，供内部映射用）
#define IDM_VOL1          237
#define IDM_VOL2          238
#define IDM_VOL3          239
#define IDM_SKIN          234   // build29.4：大橘菜单 → 大橘皮肤（皮肤包选择/导入）
// 皮肤面板（Daju_1 改版）：行号改成连续段 3200..3223，多装皮肤时最大化也能一屏铺开；
// 磁贴视图用 3600..3623 一组独立 id，点哪块就换哪套。
#define IDC_SKIN_ROW0     3200  // 皮肤列表第 1 行（点击即切换）
#define IDC_SKIN_ROWMAX   24    // 列表最多 24 行（3200..3223）
#define IDC_SKIN_ROW1     3201
#define IDC_SKIN_ROW2     3202
#define IDC_SKIN_ROW3     3203
#define IDC_SKIN_ROW4     3204
#define IDC_SKIN_ROW5     3205
#define IDC_SKIN_IMPORT   3224  // 导入 .daju-skin 皮肤包（原 3206，让出行号空间）
#define IDC_SKIN_DIR      3225  // 打开皮肤目录
#define IDC_SKIN_CLOSE    3226  // 关闭皮肤面板
#define IDC_SKIN_MAXTGL   3227  // 最大化 / 还原
#define IDC_SKIN_TILE     3228  // 磁贴视图 / 列表视图 切换
#define IDC_SKIN_PREV     3229  // 上一页（装太多皮肤时翻页）
#define IDC_SKIN_NEXT     3230  // 下一页
#define IDC_SKIN_TILE0    3600  // 磁贴第 0 块（3600..3623）
#define IDC_SKIN_TILEMAX  24
// 皮肤改名小窗（右键任一套皮肤 → 改名）：名称默认取 skin.ini 的 name=，
// 改过之后以用户改的为准，不再读文件里那个名字
#define IDC_SKN_EDIT      3250  // 名字输入格
#define IDC_SKN_OK        3251  // 确定
#define IDC_SKN_DEF       3252  // 恢复文件里的默认名
#define IDC_SKN_CLOSE     3253  // 取消 / 关闭
#define IDC_SKNM_RENAME   3260  // 右键小菜单：重命名
#define IDC_SKNM_DEL      3261  // 右键小菜单：删除这套皮肤（按两次才真删）
#define IDC_SKNM_CLOSE    3262  // 右键小菜单：取消
#define IDM_BROWSER       232   // 大橘菜单 → 大橘浏览器
#define IDC_BR_CLOSE      1130  // 浏览器面板右上角关闭钮（本体绘制）
#define IDC_BR_MAX        1131  // 浏览器面板右上角最大化 / 还原钮（本体绘制）
#define IDC_BR_TAB        1132  // 工具条：新建标签页
#define IDC_BR_FAV        1133  // 工具条：收藏夹
#define IDC_BR_DL         1134  // 工具条：下载
#define IDC_BR_WS         1135  // 工具条：工作区
#define IDC_BR_SET        1136  // 工具条：设置
#define IDC_BR_MIN        1137  // 浏览器面板右上角最小化（收起）钮（本体绘制）
#define IDC_BR_GO         1138  // 地址栏回车 / 打开（EDIT 子类化通知父窗）
#define IDC_BR_URLTIMER    1139  // 定时把当前网址回显到地址框
#define IDC_BR_BACK        1140  // 地址栏左侧：后退箭头（无后退历史时变暗不可点）
#define IDC_BR_FWD         1141  // 地址栏左侧：前进箭头（未后退过时变暗不可点）
#define IDC_BR_HOME        1142  // 地址栏左侧：回新建标签页（首页）
#define IDC_BR_RELOAD      1143  // 地址栏左侧：刷新
#define IDC_BR_SEARCH      1144  // 右侧搜索框回车（只用默认搜索引擎）
#define IDC_BR_MORE        1145  // 最右侧「…」：弹出功能面板
#define IDC_BR_SEARCHFOCUSURL 1146  // 网址框空白处点击：聚焦网址框
#define IDC_BR_STAR        1147  // 网址框左侧星标：一键加入收藏夹// 大橘邮箱（build29.9+）：IMAP 收信提醒
#define IDM_MAIL          241   // 大橘菜单 → 大橘邮箱
#define IDC_MAIL_ADDR     3240
#define IDC_MAIL_PASS     3241
#define IDC_MAIL_HOST     3242
#define IDC_MAIL_PORT     3243
#define IDC_MAIL_TOGGLE   3244
#define IDC_MAIL_CHECK    3245
#define IDC_MAIL_SAVE     3246
#define IDC_MAIL_STATUS   3247
#define IDC_MAIL_LAST     3248
#define IDC_MAIL_CLOSE    3249// 一句话速记窗（build29.9+）：Ctrl+Alt+Q 弹出
// 大橘邮箱服务商预设与 SMTP 字段（build29.9+ 第二轮）
#define IDC_MAIL_P_QQ     3260
#define IDC_MAIL_P_163    3261
#define IDC_MAIL_P_126    3262
#define IDC_MAIL_P_OL     3263
#define IDC_MAIL_P_GMAIL  3264
#define IDC_MAIL_P_CUSTOM 3265
#define IDC_MAIL_SMTP     3266
#define IDC_MAIL_SMTP_PORT 3267
#define IDC_QUICK_TEXT    3250
#define IDC_QUICK_STICKY  3251
#define IDC_QUICK_TODO    3252
#define IDC_QUICK_CLOSE   3253
// 大橘邮箱 · 邮件列表窗与读信窗（build29.9+ 第四轮）
#define IDM_WEBMODE       242   // 大橘菜单 → 网页跳转：大橘内部浏览器（默认）/ 系统默认浏览器
#define IDM_CHECKUPDATE   243   // 大橘的家 → 系统与安全：检查更新（2026-11-30 在线更新入口）
#define IDM_GUIDE         244   // 大橘的家 → 系统与安全：再看一次新手引导（2026-11-30）
#define IDC_MAIL_LIST     3268  // 邮箱面板 → 看邮件（打开邮件列表窗）
#define IDC_ML_ROW0       3400  // 列表中一行一封（3400..3411；原先 3280 段与标题/状态/刷新 撞号，已挪开）
#define IDC_ML_ROWMAX     8
#define IDC_ML_STATUS     3290
#define IDC_ML_TITLE      3289  // 列表窗标题（带当前账户名）
#define IDC_ML_REFRESH    3291
#define IDC_ML_CLOSE      3292
#define IDC_MV_TITLE      3300
#define IDC_MV_HEAD       3301
#define IDC_MV_TEXT       3302
#define IDC_MV_UP         3303
#define IDC_MV_DOWN       3304
#define IDC_MV_COPY       3305
#define IDC_MV_BACK       3306
#define IDC_MV_CLOSE      3307
#define IDC_MV_LINK0      3308  // 正文里抽出来的网址（最多 3 个，点一下按设置跳转）
#define IDC_MV_LINK1      3309
#define IDC_MV_LINK2      3310
// build29.9+ 第五轮：两个邮件窗口改成真窗口（自绘三钮 / 拖动 / 边缘缩放）
#define IDC_MV_MIN        3311
#define IDC_MV_MAX        3312
#define IDC_MV_TRANS      3313  // 读信窗：翻译 / 看原文 切换
#define IDC_ML_MIN        3293
#define IDC_ML_MAX        3294
#define IDC_ML_ROWMAX2    12    // 窗口拉高后最多铺 12 行
#define IDC_ML_SPAMSHOW   3295  // 列表窗：显示/隐藏被判为广告的邮件
#define IDC_ML_PREV       3296  // 列表翻到更早一页
#define IDC_ML_NEXT       3297  // 翻回较新一页
// 多邮箱账户（最多 3 个）
#define IDC_MAIL_ACC0     3320
#define IDC_MAIL_ACC1     3321
#define IDC_MAIL_ACC2     3322
#define IDC_MAIL_ACCDEL   3323
#define IDC_MAIL_ACCREST  3324  // 邮箱面板：恢复上一次删掉的账户（删除前自动备份）
// 广告邮件自动拦截
#define IDC_MAIL_SPAM     3330  // 邮箱面板：广告拦截开关
#define IDC_MAIL_SPAMAPI  3331  // 邮箱面板：接入 AI 过滤（需 API Key）
// build29.9+ 第六轮：大橘邮箱主窗三个页签（看邮箱 / 发邮件 / 设置）
#define IDC_MAILTAB_LIST  3413
#define IDC_MAILTAB_COMP  3414
#define IDC_MAILTAB_SET   3415
#define IDC_MC_TO         3416  // 发邮件：收件人
#define IDC_MC_SUBJ       3417  // 发邮件：主题
#define IDC_MC_BODY       3418  // 发邮件：正文
#define IDC_MC_SEND       3419  // 发邮件：发送
#define IDC_MC_STATUS     3420  // 发邮件：状态行
#endif



