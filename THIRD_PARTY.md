# SnowFrame 授权范围与致谢

本项目原创固件、预览及离线处理脚本按 [MIT](LICENSE) 发布。installer 目录下的安装器代码按 [GNU GPL v3.0 only](installer/LICENSE) 发布。固件镜像作为独立数据交给开发板运行。以下代码、字体、素材和数据另有许可，保留各自原声明。发布二进制时请一并附上适用声明与对应源码。

## 可分发的场景

本版提供卡瓦格博东壁、贡嘎近远景和 [28 个世界雪峰机位](scenes/worlds.json)，共 31 景。保留通用渲染代码，编号 3 不参与菜单、外卡读取和打包。索松村实拍及其衍生场景、缩略图与设备镜像未随本版分发。

## 山与天空

- 可选场景的地平线参数也使用了 90 米高程数据。produced using Copernicus WorldDEM-90 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA. All rights reserved.

- 贡嘎山脊手动参考 Kogo 的 [Minya Konka West Summit Range](https://commons.wikimedia.org/wiki/File:Minya_Konka_West_Summit_Range.JPG)（2010-10-16）。从照片采样、校正并用于地形投影的轮廓及校正曲线沿用 [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)。未附原照片。
- Contains modified Copernicus Sentinel data (2023, 2024, 2025, 2026), processed by ESA. [Sentinel-2 L2A](https://registry.opendata.aws/sentinel-2-l2a-cogs/)
- [Copernicus DEM GLO-30 / GLO-90](https://registry.opendata.aws/copernicus-dem/) · [数据许可](https://documentation.dataspace.copernicus.eu/APIs/SentinelHub/Data/DEM/resources/license/License-COPDEM-30.pdf)。采用裁切、投影、细分、地形遮挡和光照预计算。图像及预计算素材复用时请保留数据来源和适用许可。
- produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved
- 依法或受托负责 Copernicus 计划的机构不承担使用 Copernicus WorldDEM-30 所产生的责任。
- 天气数据由 [Open-Meteo](https://open-meteo.com/) 提供，按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 转换单位、取整、本地化。联网定位使用 [ipwho.is](https://ipwho.is/)。使用服务须遵守提供商条款。

## 板端

- Noto Sans SC 点阵字形，见 [SIL OFL 1.1](board/components/snow/OFL.txt)。
- [ESP-IDF](https://github.com/espressif/esp-idf) 与适配自微雪 07_ES8311 示例的音频驱动，保留 [Apache-2.0](board/main/audio_LICENSE.txt) 及各组件声明。
- [dr_libs](https://github.com/mackron/dr_libs) 见 [原许可](board/main/dr_libs/LICENSE) 和同目录 revision.txt。
- [esp_audio_codec](https://github.com/espressif/esp-adf-libs/tree/d98cd582f0b7dc2b8fb187f898ad98c8dcb5f958/esp_audio_codec) 含预编译库和头文件，按 [Espressif Modified MIT](board/main/esp_codec/LICENSE) **仅用于乐鑫产品**。移植到其他厂商芯片前请移除此库并更换音频实现。

## Windows 安装器

使用 Python 3.12、Tcl/Tk、Pillow、pySerial、[esptool v4.9.0](https://github.com/espressif/esptool/tree/v4.9.0)（GPL-2.0-or-later）及其依赖，使用 PyInstaller 打包。版本清单见 [installer/requirements.txt](installer/requirements.txt)，构建方法见 [docs/BUILD.md](docs/BUILD.md)。EXE 的“许可与第三方声明”可查看随附声明。
