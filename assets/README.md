# assets/ — 需要自备，不在仓库内

这个目录里的文件**没有随仓库发布**。源码编译时 `src/app.rc` 会直接引用它们，缺任何一个都会让 `windres` 报 `file not found`，链接不出 exe。

为什么不放：角色形象、皮肤、图标、音效属于美术素材，著作权与 EULA 保留，不在 MIT 许可证范围内（见仓库根 `LICENSE` 与下载仓库的 `EULA.md`）。代码开源，素材不开放，这是有意的区分。

## 需要的文件

| 文件 | 用途 | 形式 |
| --- | --- | --- |
| `daju.ico` | 主程序图标、安装器图标 | Windows ICO，含 16/32/48/256 |
| `house.ico` | 右键菜单「大橘的家」 | ICO |
| `daju_browser.ico` | 浏览器面板与任务栏图标 | ICO |
| `idle_0.png` `idle_1.png` | 待机两帧 | 透明背景 PNG |
| `happy.png` | 高兴/被摸 | 透明背景 PNG |
| `walk_0.png` … `walk_3.png` | 走动四帧 | 透明背景 PNG |
| `squat_0.png` … `squat_2.png` | 蹲坐三帧 | 透明背景 PNG |
| `pet_0.png` `pet_1.png` `pet_2.png` | 抚摸/互动 | 透明背景 PNG |
| `meow_clean.wav` | 喵声（去噪版） | 16-bit PCM WAV |
| `purr.wav` | 呼噜声 | 16-bit PCM WAV |

## 自己准备一套

想从源码编译出能跑的版本，可以把任意同尺寸 PNG/WAV 按上表命名放进来，程序只看文件名和资源 ID，不校验图像内容。想验证编译链路而不关心画面，用占位图即可；要发布，只能使用作者授权的素材。

需要完整的一套做正式发布，走下载仓库的 Release 拿安装包，不要去仓库里找素材——那是有意不提供的。
