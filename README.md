# 三国志11 Mac

在 Apple 芯片 Mac 上运行 Windows 繁体中文版《三国志11 威力加强版》。游戏保留 PC 版鼠标操作，可在「環境設定」切换渲染分辨率，也可拖动窗口边缘或角落按当前画面比例缩放。拥有日版 PS2 加强版的玩家还可以在本机导入八个专属任务。

- [手把手教程 · 从下载到进入 PS2 八关](docs/ps2-missions.md)
- [下载 macOS 安装包](https://github.com/coattail/San11_mac/releases/latest)

## 适用系统和游戏版本

| 项目 | 要求 |
| --- | --- |
| Mac | Apple 芯片，macOS 27 或更新版本 |
| PC 版 | 已安装或从自己的介质恢复的繁体中文版《三国志11 威力加强版》，资料夹包含 `san11pk.exe` 和完整 `Media` |
| PS2 八关 | 可选。日版《三國志11 with パワーアップキット》SLPM-66701 1.01 的自备 ISO，或从该光盘提取的 `S11PKRES.BIN` |
| 可用磁盘空间 | 建议至少预留 5 GB，供运行环境、游戏副本和导入时的临时文件使用 |

公开安装包提供启动器、Metal 运行环境和本地导入工具。游戏程序、素材、PS2 镜像和存档均由玩家自备。导入和运行在本机进行。玩家需按所持原版的许可使用相关文件。

光荣特库摩目前在 Steam 提供支持繁体中文的 Windows 版。仓库已验证的是下表对应的文件版本，Steam 当前版本的导入兼容性尚未验证。请先对照校验值确认手头的 Windows 版。[光荣特库摩 Steam 商店页](https://store.steampowered.com/app/628070/?l=schinese)

本工具目前按下面的版本校验。地区不同、更新版和其他渠道的游戏即使名称相同，文件也可能有差异，尚未验证这些版本。

| 文件 | 对应 SHA-256 |
| --- | --- |
| PC `san11pk.exe` | `30d33b44876b84a8e87570873a86de88c65d2491c7e1cdeeb5883dc4b12feefb` |
| PC `Media/msg/S11MSG03.s11`（导入八关时校验） | `88c5d07389a57ecf3c2f21ded55dd578cebce0f460c8e1fa5a86de8b83b9d53f` |
| PC `Media/script/data/TS000000.s11`（导入八关时校验） | `19df710138fbcb7fed8f82d9e7ef51b683f2775c54b4bce59bae6e5c82e2d38e` |
| PS2 `S11PKRES.BIN`（ISO 内部文件） | `b667bf487a0a75d7904d26b31f410baeb5dde28d65527843c9b02d58e2893dd8` |

## 安装与首次启动

1. 从 Releases 下载 `San11-Mac-1.2.3-arm64.dmg`，打开后把「三國志11 Mac」拖入「应用程序」。
2. 从「应用程序」打开游戏，定位你已存放在 Mac 上的 PC 版游戏资料夹，选择同时包含 `san11pk.exe` 和 `Media` 的那一级。
3. 需要八关时，点「選擇 PS2 檔案」，打开自备 ISO 或资源档。只玩电脑版时，选择「只匯入 PC 版」。
4. 首次启动会校验并复制游戏资料，再解压 Metal 运行环境。进入游戏后，通过「遊戲教學 → 更多任務」选择要玩的关卡。以后从「应用程序」打开即可。

切换分辨率时，从游戏主菜单进入「項目 → 環境設定」，在「畫面模式」中选一项 `Window`，再点「決定」。

发布包使用本地签名，尚无 Apple 公证。下载后可在「终端」用下面的命令和 Releases 同时发布的 `.sha256` 文件核对下载完整性。应用能否直接打开取决于电脑的安全设置。[Apple 的应用安全说明](https://support.apple.com/zh-cn/102445)

```sh
cd ~/Downloads
shasum -a 256 -c San11-Mac-1.2.3-arm64.dmg.sha256
```

## 八个任务

董卓追讨战、黄巾讨伐战、刘备讨伐战、官渡前哨战、黄祖讨伐战、麦城脱出战、南蛮防卫战和街亭防卫战。导入时读取自备光盘上的地图和事件，武将名按繁中 PC 的人物对应表匹配。公开版默认使用从光盘读取并转换字码的日语对话，菜单和关卡名显示为繁体中文。

已有繁中对话 JSON 时，在导入向导中选择「匯入 PS2 和繁中對話」。JSON 的键为 `"0"` 至 `"224"`，值是繁中字符串。形如 `{0}` 的控制符需要依原顺序保留。要从自己的光盘导出可编辑的对话表，可以在源码目录运行下面的命令。

```sh
python3 importer/import_game.py --ps2 "/path/to/your-disc.iso" --export-dialogue dialogue.json
```

## 存档、更新和故障排查

- **存档位置**。启动器菜单「開啟存檔資料夾」指向 `~/Library/Application Support/San11Mac/Saves/Koei/San11 Tc/SaveData`。从 Windows 或旧本地版迁移时，先退出游戏，备份目标目录，再复制自己的存档文件。
- **更新**。退出游戏后，在「应用程序」用新版替换 App。游戏副本和存档存放在应用支持目录。重新导入时，旧游戏副本保存在同目录的 `Imported.previous-…` 中。
- **找不到更多任务**。确认首次导入时选择了 PS2 文件，再从「遊戲教學」找入口。需要补导时，退出游戏，按住 Option 打开启动器并保持按住，直到重新显示导入向导。
- **版本不符**。优先检查源文件是不是 Windows 繁体中文版威力加强版，以及所选资料夹是否包含 `Media`。如安装器显示 SHA-256，可与上表比较。
- **黑屏或启动失败**。打开 `~/Library/Application Support/San11Mac/Logs/game.log`，在报告问题时附 Mac 型号、macOS 版本、游戏版本和日志中最新一次启动的错误段落。请勿上传游戏资源、光盘镜像或存档。
- **想重装**。先备份 `SaveData`，退出游戏，再删除应用本体。应用支持目录包含已导入的副本和存档，请核对后自行处理。

## 性能记录

在 Apple M1 上以 2400×1800 游戏窗口测试，两关各取开场战场的约 20 秒渲染数据。结果用于对比同一台 Mac 上的渲染路径。

| 关卡 | WineD3D OpenGL | Metal |
| --- | ---: | ---: |
| 麦城脱出战 | 17.3 帧/秒 | 59.7 帧/秒 |
| 街亭防卫战 | 21.8 帧/秒 | 59.1 帧/秒 |

## 从源码打包

需要 Apple 芯片 Mac、Xcode Command Line Tools、带 PyInstaller 的 Python 和 `i686-w64-mingw32-clang++`。构建脚本将校验并打包 Mach9 0.7.0 官方 Arm64 运行时。源码、许可证和第三方组件来源可在官方运行时的 `wine/share/licenses` 中查询。[Mach9 0.7.0](https://github.com/athei/mach9/releases/tag/v0.7.0)

```sh
python3 -m venv .venv
.venv/bin/python -m pip install pyinstaller==6.22.3
mkdir -p dist
PYTHON="$PWD/.venv/bin/python" \
MINGW_COMPILER="/path/to/i686-w64-mingw32-clang++" \
PYTHON_LICENSE="/path/to/Python/LICENSE" \
tools/build-release.sh dist
```

游戏名称和游戏内容的权利归原权利人所有。公开版本由项目仓库维护，与原游戏发行商无关。
