<div align="center">

# SnowFrame · 雪山画框

把日照金山装进口袋。

[下载 Windows 一键安装器](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-Windows-x64.exe)　·　[31 景离线预览](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-Preview.html)　·　[经典三景延时](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/Three-Scenes-30s.mp4)

<img src="tests/predawn-pink.png" width="24%" alt="天亮前的粉色雪坡"><img src="tests/predawn-fade.png" width="24%" alt="粉光渐退"><img src="tests/predawn-red.png" width="24%" alt="第一缕阳光照亮卡瓦格博"><img src="tests/predawn-gold.png" width="24%" alt="金色晨光沿东壁铺开">

*卡瓦格博东壁，晨光模拟的四个时刻。画面来自固件渲染器。*

<img src="docs/gongga-close-dawn.png" width="24%" alt="黎明前的粉光映上贡嘎主峰"><img src="docs/gongga-close-noon.png" width="24%" alt="正午蓝天下的贡嘎雪脊与岩壁"><img src="docs/gongga-close-sunset.png" width="24%" alt="落日将贡嘎主峰染成金色"><img src="docs/gongga-close-twilight.png" width="24%" alt="暮色中的贡嘎主峰和云海">

*贡嘎近景 · 晨前粉光、正午雪脊、日落金山与暮色云海。从 TF 卡加载这一视角。*

</div>

轻轻转动画框，近处的山脊掠过云层，远处的雪峰仍留在镜框深处。把它放回桌上，视角会慢慢回正。山上的光跟着日期和时间走，你也可以右滑，让一天在 30 秒里过去。

SnowFrame is a motion-responsive ESP32-S3 mountain frame with 31 layered views, seasonal sunlight, a touch clock and a 30-second day cycle. [Windows installer and preview](https://github.com/LuoBoBo712/SnowFrame/releases/latest)

## V0.58 · 从昆布冰川到巴塔哥尼亚

<img src="docs/everest.png" width="24%" alt="昆布冰斗上空看珠峰西南壁"><img src="docs/ama.png" width="24%" alt="庞波切方向的阿玛达布拉姆峰"><img src="docs/matterhorn.png" width="24%" alt="马特洪峰东北双壁"><img src="docs/fitzroy.png" width="24%" alt="菲茨罗伊峰东侧岩塔">

*从左到右依次为珠峰西南壁、阿玛达布拉姆峰、马特洪峰和菲茨罗伊峰。[查看全部 31 个机位与对应文件](scenes/README.md)*

- **无卡看梅里，插卡再加 30 景。** 珠峰有西南壁全景、西脊特写和昆布冰川三个视角。左滑进入选景，点标题栏左右箭头翻页。每次只加载当前选中的外置场景。
- **看山的时间和手里的时间分开。** 雪峰按各自经纬度、日期和当地标准时计算太阳位置，星空随时间移动。时钟与天气仍显示设备端信息。日照、冰雪与云层是视觉模拟，未加入当地夏令时。
- **息屏省电。** 电池供电时静置 120 秒自动息屏，待机时暂停联网，空闲可轻睡眠。短按中键、触摸屏幕或接入供电可唤醒。正在播放的音乐可以继续。实际电池续航尚未测定。
- **从 V0.53 升级。** 请一并更新 TF 文件。新版贡嘎用 GRCLOSE.BIN、GRWIDE.BIN，原来的 GGCLOSE.BIN、GGWIDE.BIN 可留给旧版。安装器不自动清除旧文件。

<img src="tests/gallery-public.png" width="24%" alt="七页选景"><img src="tests/settings-music.png" width="24%" alt="音乐播放与进度条"><img src="tests/settings-playlist.png" width="24%" alt="按文件名选歌"><img src="tests/settings-idle.png" width="24%" alt="亮度和配网">

[观看 16 秒操作演示](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-UI.mp4) · [下载 30 个 TF 场景](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-TF.zip) · [版本说明](docs/RELEASE.md)

- 四向菜单会跟着手指移动。拖到一半可以停住，反向拉回即可取消。松手时按最终距离决定展开还是收回。
- 音乐支持后台播放、进度拖动和播放列表。画框可记住最近成功连接的 5 个 Wi-Fi 网络。
## 先看一场日出

手边没有板子也能试。下载上方 HTML 文件，保存后用桌面浏览器打开，按页面提示拖动画面和切换场景。网页无需联网，天气和电量为演示值。拖动画面中间模拟倾斜，从左、右边缘拖出光照或选景菜单。在选景列表上下滚动，按 D 切换演示，按 1、2、3 切换视角，按 F 进入全屏。

| 梅里雪山 | 贡嘎近景 | 贡嘎远景 |
| --- | --- | --- |
| 从东侧平视卡瓦格博，望向明永冰川 | 靠近峰顶，观察积雪和岩壁 | 拉远视角，观察山脊和傍晚的金光 |
| 内置 · 无卡可用 | TF 卡 · GRCLOSE.BIN | TF 卡 · GRWIDE.BIN |

## 装到开发板上

只支持 [微雪 ESP32-S3-Touch-AMOLED-2.16](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16)，480 × 480 AMOLED、ESP32-S3R8、8 MB PSRAM、16 MB Flash。USB 标识相同的其他板也可能被检测到，**请核对实物型号**。

1. 用 Type-C 数据线连接一块目标板，关闭占用串口的软件。在 Windows 10 / 11 x64 上打开 [SnowFrame 安装器](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-Windows-x64.exe)，核对板型后点「一键安装」并确认。安装期间保持供电，等画框自动重启。只看梅里无需 TF 卡。
2. 用读卡器连接 FAT32 卡，完整安装请预留 45 MB 空间。点安装器的「导出 TF 场景」，选择卡根目录，或手动解压 [TF 场景包](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-TF.zip)，把需要的 .BIN 文件放在卡根目录，支持只装一部分。导出时会跳过已有的相同文件，遇到同名不同内容会停止。**开发板的 USB 串口只用于刷机，卡文件用读卡器复制。**
3. 画框关机后插卡，开机静置两秒，试着左右和前后倾斜。左滑选择山景，右滑打开 30 秒昼夜演示。重启后回到梅里。一次只加载当前选中的外置场景。
4. 需要校时和天气时，从顶边下滑，点「开始配网」。按屏幕提示用手机连接 Gongga-Setup 热点，在浏览器打开 http://192.168.4.1 ，填写 2.4 GHz Wi-Fi 信息。

**安装会替换开发板上的原系统。** 首次安装或引导不匹配时，工具先在本机 `%LOCALAPPDATA%\SnowFrame\Backups` 保存并校验整片 16 MB Flash 备份。新分区会初始化设置。备份可能含私人配置，请妥善保存，切勿公开。已识别相同引导和分区时只更新应用，完全相同则跳过写入。安装器未做商业代码签名，建议核对 [SHA-256 清单](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SHA256SUMS.txt) 及下载来源。

## 日常使用

| 操作 | 功能 |
| --- | --- |
| 轻点画面 | 显示或隐藏时间、天气和电量 |
| 左滑 | 在梅里和已装入 TF 卡的山景间切换 |
| 右滑 | 打开或关闭 30 秒昼夜循环，不影响真实时钟 |
| 从顶边下滑 | 亮度和 Wi-Fi 设置 |
| 从底边上滑 | TF 音乐播放器，手动点播，建议先用 FLAC 或 MP3 |
| 电源键 | 短按息屏或唤醒，长按关机 |

**收起菜单**　反向滑动或点右上角 ×。拖动达到 40% 屏宽或屏高（192 像素）即可完成操作，短拉松手会退回。起点距目标边缘不足 192 像素时，拖动至少 48 像素并到达距边缘 10 像素以内也可完成操作。

**听音乐**　将自备歌曲放在 TF 卡根目录或下三级文件夹内。上滑后点「列表」，左右翻页选歌，最多 96 首。支持 FLAC、MP3、WAV、AAC 和部分 M4A，实际兼容性取决于编码。点击或拖动金色进度条跳转，蓝色滑条调音量。点击「播完停止」依次切换单曲循环、列表循环和随机播放。重启后恢复「播完停止」。下滑或点 × 收起后继续后台播放，在播放器中暂停。息屏时播放会增加耗电。

使用电池时，静置 120 秒自动息屏。低电量保护在电池放电且连续读到低于 5% 后触发。实际续航和关机阈值仍需更多实机测试。

配置联网后，设备使用网络校时并维护 RTC，通过 ipwho.is 估算公网 IP 所在城市，并向 [Open-Meteo](https://open-meteo.com/) 查询天气，城市可能有偏差。山体日照始终按对应山峰的位置计算。断网也可以看山和演示。联网配置保存在板上，当前未启用设置分区加密，请妥善保管设备及其备份。固件不含个人账号、Wi-Fi 密码、天气密钥或音乐。

## 安装时遇到问题

- **没识别到串口**　确认 USB 数据线和串口占用情况。必要时按住 BOOT，短按复位键后松开 BOOT，待 USB 重新出现再安装。
- **只能看到梅里**　请检查 TF 卡是否为 FAT32，文件是否直接位于卡根目录。也可从 [场景清单](scenes/README.md) 单独下载喜欢的视角。已有同名文件时先备份。
- **南迦巴瓦在哪里**　公开版共 31 景。索松村实拍衍生素材尚未确认公开分发许可，未随安装器、预览或源码提供。
- **安装中断**　检查接线并重新进入下载模式后再试，保留最早的完整备份。不要把单独的 firmware.bin 当成整片镜像。
- **需要恢复原系统**　见 [备份与恢复](docs/RECOVERY.md)。报告问题时请提供板型、系统版本、操作步骤和脱敏后的提示，切勿上传整片备份。

## 它如何工作

电脑预先计算地形、遮挡和不同太阳角度的光照，把山体按深度分层。板端读取 QMI8658 姿态，按深度移动各层并插值 RGB565 调色板，合成云层、框壁和触摸界面。晨前粉光来自视觉模拟，实际日照还会受云量和大气条件影响。

- [从源码构建固件、EXE 和网页预览](docs/BUILD.md)
- [测试范围与实机数据](docs/TESTS.md)
- [山体渲染](board/components/snow/frame.cpp) · [太阳位置](board/components/snow/solar.h) · [传感器跟随](board/main/follow.h) · [TF 场景管理](board/main/scenecard.cpp)

欢迎带着你所在城市能看到的山来改装。提交新山景时，请写明坐标、机位、数据来源和许可，附一张 480 × 480 预览，并说明内存和 Flash 的变化。

## 开源许可

原创固件、预览和离线脚本采用 [MIT](LICENSE)，Windows 安装器采用 [GPL-3.0-only](installer/LICENSE)。字体、地形和第三方代码各自保留原许可，其中乐鑫预编译音频库限乐鑫产品使用。详见 [数据来源和第三方声明](THIRD_PARTY.md)。

Contains modified Copernicus Sentinel data (2024, 2025), processed by ESA.

produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved
