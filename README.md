<div align="center">

# SnowFrame · 雪山画框

把日照金山装进口袋。

[下载 Windows 一键安装器](https://github.com/LuoBoBo712/SnowFrame/releases/latest/download/SnowFrame-0.32-Windows-x64.exe)　·　[离线交互预览](https://github.com/LuoBoBo712/SnowFrame/releases/latest/download/SnowFrame-Preview.html)　·　[三景延时视频](https://github.com/LuoBoBo712/SnowFrame/releases/latest/download/Three-Scenes-30s.mp4)

<img src="tests/predawn-pink.png" width="24%" alt="天亮前的粉色雪坡"><img src="tests/predawn-fade.png" width="24%" alt="粉光渐退"><img src="tests/predawn-red.png" width="24%" alt="第一缕阳光照亮卡瓦格博"><img src="tests/predawn-gold.png" width="24%" alt="金色晨光沿东壁铺开">

*卡瓦格博东壁，晨光模拟的四个时刻。画面来自固件渲染器。*

<img src="docs/gongga-close-dawn.png" width="24%" alt="黎明前的粉光映上贡嘎主峰"><img src="docs/gongga-close-noon.png" width="24%" alt="正午蓝天下的贡嘎雪脊与岩壁"><img src="docs/gongga-close-sunset.png" width="24%" alt="落日将贡嘎主峰染成金色"><img src="docs/gongga-close-twilight.png" width="24%" alt="暮色中的贡嘎主峰和云海">

*贡嘎近景 · 晨前粉光、正午雪脊、日落金山与暮色云海。此视角内置于画框，无需 TF 卡。*

</div>

轻轻转动画框，近处的山脊掠过云层，远处的雪峰仍留在镜框深处。把它放回桌上，视角会慢慢回正。山上的光跟着日期和时间走，你也可以右滑，让一天在 30 秒里过去。

SnowFrame is a motion-responsive ESP32-S3 mountain frame with three layered landscapes, seasonal sunlight, a touch clock and a 30-second day cycle. [Windows installer and preview](https://github.com/LuoBoBo712/SnowFrame/releases/latest)

## 先看一场日出

手边没有板子也能试。下载上方 HTML 文件，保存后用桌面浏览器打开，按页面提示拖动画面和切换场景。网页无需联网，天气和电量为演示值。

| 梅里雪山 | 贡嘎近景 | 贡嘎远景 |
| --- | --- | --- |
| 从东侧平视卡瓦格博，望向明永冰川 | 靠近峰顶，观察积雪和岩壁 | 拉远视角，观察山脊和傍晚的金光 |
| TF 卡 · MEILI30.BIN | 内置 · 无卡可用 | TF 卡 · GGWIDE.BIN |

## 装到开发板上

只支持 [微雪 ESP32-S3-Touch-AMOLED-2.16](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16)，480 × 480 AMOLED、ESP32-S3R8、8 MB PSRAM、16 MB Flash。USB 标识相同的其他板也可能被检测到，**请核对实物型号**。

1. 需要三个视角时，先断电插入一张可用的 FAT32 TF 卡，预留至少 4 MB 空间。用 Type-C 数据线连接电脑，只接一块目标板，关闭串口监视器。
2. 在 Windows 10 / 11 x64 上运行 [SnowFrame 安装器](https://github.com/LuoBoBo712/SnowFrame/releases/latest/download/SnowFrame-0.32-Windows-x64.exe)。无需安装 Python 或开发环境。核对型号后点「一键安装」并确认，等画框自动重启。
3. 开机后先静置两秒，再轻轻前后、左右倾斜。左滑选梅里，右滑打开演示。前约 2 秒山肩泛粉，约 4 秒粉光退去，随后峰顶逐渐转为红金色。
4. 需要校时和天气时，从屏幕顶边下滑并点「开始配网」。用手机连接屏幕提示的 Gongga-Setup 热点，在浏览器打开 `http://192.168.4.1`，填写 2.4 GHz Wi-Fi 信息。

**安装会替换开发板上的原系统。** 首次安装或引导不匹配时，工具先在本机 `%LOCALAPPDATA%\SnowFrame\Backups` 保存并校验整片 16 MB Flash 备份。新分区会初始化设置。备份可能含私人配置，请妥善保存，切勿公开。已识别相同引导和分区时只更新应用，完全相同则跳过写入。安装器未做商业代码签名，建议核对 [SHA-256 清单](https://github.com/LuoBoBo712/SnowFrame/releases/latest/download/SHA256SUMS.txt) 及下载来源。

## 日常使用

| 操作 | 功能 |
| --- | --- |
| 轻点画面 | 显示或隐藏时间、天气和电量 |
| 左滑 | 切换山景，设备会记住选择 |
| 右滑 | 打开或关闭 30 秒昼夜循环，不影响真实时钟 |
| 下滑 | 亮度和 Wi-Fi 设置 |
| 上滑 | TF 音乐播放器，手动点播，建议先用 FLAC 或 MP3 |
| 电源键 | 短按息屏或唤醒，长按关机 |

使用电池时，静置 120 秒自动息屏。低电量保护在电池放电且连续读到低于 5% 后触发。实际续航和关机阈值仍需更多实机测试。

配置联网后，设备使用网络校时并维护 RTC，通过 ipwho.is 估算公网 IP 所在城市，并向 [Open-Meteo](https://open-meteo.com/) 查询天气，城市可能有偏差。山体日照始终按对应山峰的位置计算。断网也可以看山和演示。固件不含个人账号、Wi-Fi 密码、天气密钥或音乐。

## 安装时遇到问题

- **没识别到串口**　确认 USB 数据线和串口占用情况。必要时按住 BOOT，短按复位键后松开 BOOT，待 USB 重新出现再安装。
- **只有贡嘎近景**　关机后检查 TF 卡。工具只补缺，不格式化、不覆盖同名文件。也可以用读卡器将仓库根目录的 [GGWIDE.BIN](GGWIDE.BIN) 和 [MEILI30.BIN](MEILI30.BIN) 放到卡根目录。有同名旧文件时先另行备份。
- **安装中断**　检查接线并重新进入下载模式后再试，保留最早的完整备份。不要把单独的 firmware.bin 当成整片镜像。
- **需要恢复原系统**　见 [备份与恢复](docs/RECOVERY.md)。报告问题时请提供板型、系统版本、操作步骤和脱敏后的提示，切勿上传整片备份。

## 它如何工作

电脑预先计算地形、遮挡和不同太阳角度的光照，把山体拆成 37 层。板端读取 QMI8658 姿态，按深度移动各层并插值 RGB565 调色板，合成云层、框壁和触摸界面。晨前粉光来自视觉模拟，实际日照还会受云量和大气条件影响。

- [从源码构建固件、EXE 和网页预览](docs/BUILD.md)
- [测试范围与实机数据](docs/TESTS.md)
- [山体渲染](board/components/snow/frame.cpp) · [太阳位置](board/components/snow/solar.h) · [传感器跟随](board/main/follow.h) · [TF 场景管理](board/main/scenecard.cpp)

欢迎带着你所在城市能看到的山来改装。提交新山景时，请写明坐标、机位、数据来源和许可，附一张 480 × 480 预览，并说明内存和 Flash 的变化。

## 开源许可

原创固件、预览和离线脚本采用 [MIT](LICENSE)，Windows 安装器采用 [GPL-3.0-only](installer/LICENSE)。字体、地形和第三方代码各自保留原许可，其中乐鑫预编译音频库限乐鑫产品使用。详见 [数据来源和第三方声明](THIRD_PARTY.md)。

Contains modified Copernicus Sentinel data (2024, 2025), processed by ESA.

produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved
