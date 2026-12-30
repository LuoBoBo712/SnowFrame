# 从源码构建

雪山画框的日常开发只需编译固件。仓库带有生成好的山体、分层表、场景包、菜单和字形，可以直接离线使用这些资源。首次下载工具链需要联网。下面的命令在仓库根目录、Windows x64 PowerShell 中执行，建议项目和临时目录使用较短的纯英文路径。

## 1. 固件

用 Python 3.12 建独立环境，安装 PlatformIO。项目固定了 espressif32 6.12.0 和 ESP-IDF 5.5.0。PlatformIO 的开发板名称用于选择 ESP32-S3 工具链，驱动和引脚只适配指定的微雪 2.16 英寸板。

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tools/requirements-build.txt
.\.venv\Scripts\python.exe tools/build_firmware.py --work-root C:\sf-temp
```

构建过程会核对31 个场景包的长度和 SHA-256、根目录与板端资源的一致性、应用容量、镜像类型和分区表。输出在 `dist/payload/`，不会打开串口。镜像中含编译时间等字段，不同构建的 SHA-256 可以不同。

| 文件或用途 | 起始地址 | 说明 |
| --- | --- | --- |
| bootloader.bin | 0x000000 | ESP32-S3 引导 |
| partitions.bin | 0x008000 | 自定义分区表 |
| firmware.bin | 0x110000 | 应用容量 0x8E0000 |
| nvs | 0x9F0000 | 24 KiB 设置 |
| phy_init | 0x9F6000 | 4 KiB |

请勿把 firmware.bin 单独写到 0。构建结束后会列出应用镜像尺寸及分区余量。增加山景时应优先调整外部资源管理。

## 2. Windows 安装器

在同一仓库内使用单独的打包环境。安装器按 GPL-3.0-only 发布，运行不依赖预装 Python。

```powershell
py -3.12 -m venv installer/.venv
.\installer\.venv\Scripts\python.exe -m pip install -r installer/requirements.txt
.\installer\.venv\Scripts\python.exe installer/build.py
.\installer\.venv\Scripts\python.exe installer/test_engine.py -v
```

打包会嵌入公开版三份镜像、30 个 TF 场景文件、清单、授权声明和串口工具。构建末尾自动运行 EXE 的 `--self-test`，只检查 GUI、资源与校验，不执行刷机。模拟测试通过内存 Flash 调用 esptool 写入逻辑，不需要硬件。修改版本时同步更新镜像标识、文件名、GUI 版本号及分区约束。

## 3. 浏览器预览与渲染测试

开发时可用 Zig 0.13.0、Python、NumPy 和 FFmpeg 运行以下命令。Zig 可通过 PATH 或 ZIG 环境变量指定。测试使用主机模拟 TF 文件和设备，不需要实际开发板。

```powershell
python preview/build.py . -o dist/SnowFrame-Preview.html
python tests/predawn.py --output dist/dawn
python tests/frames58.py
python tests/scenecard.py
python tools/package_tf.py
python tests/gallery_ui.py
python tests/interaction.py
python tests/drag53/check.py
python tests/slide52/check.py
python tests/wifi/check.py
python tests/background49/check.py
python tests/order51/check.py
python tests/codec50/check.py
python tests/aac50/check.py
python tests/three_scenes.py
```

操作演示默认输出 dist/SnowFrame-UI.mp4。网页使用 WebAssembly 和内嵌资源，时钟面板的天气与电量为示意。晨光测试覆盖三景、三个日期、实时和演示两种时间轴。

## 4. 资源和版本对应

- 本版可直接用仓库内资源编译。梅里打包进应用，板端的 GGCLOSE.BIN 和 GGINSTALL.BIN 仅用于开发与校验，写卡请使用 scenes 目录里的 GRCLOSE.BIN、GRWIDE.BIN 和 W04.BIN 到 W31.BIN。内存中同时只保留一个外置场景。
- [场景目录](../scenes/README.md)给出机位和文件的对应关系。[打包脚本](../tools/package_tf.py)只提取已通过校验的文件，压缩包还附有授权和使用说明。
- 用 Pillow 13 和 Noto Sans SC 可变字体执行 python tools/relief_menu.py --font NotoSansSC-VF.ttf，从 source/menu-inputs 的紧凑图集重建菜单。修改机位顺序时需同时核对场景编号及标定数据。
- 世界雪峰与珠峰三机位用 7 × 7 子射线采样，梅里和贡嘎用 3 × 3。高程与光学影像经过插值、雪槽细化和遮挡预计算，视觉细分不能提高源数据的测量精度。详见 [数据许可](../THIRD_PARTY.md)。
- [world_packs.py](../tools/world_packs.py) 记录了将独立机位的 EVEREST.BIN、地平线与星表合并为外卡包的步骤。输入为含 catalog.json、checks/manifest.json 与 scenes 子目录的离线烘焙工程，仓库提供直接可用的合并成品。源影像、完整高程瓦片和离线工程没有打入安装器。
- terrain、source 和根目录的烘焙脚本保留早期梅里与贡嘎的投影流程，需要 NumPy、SciPy、rasterio、pyproj 等。它们会覆盖同名文件，无法直接重建本次精修成果，请在单独分支中实验。
