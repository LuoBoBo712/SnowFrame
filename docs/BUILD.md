# 从源码构建

雪山画框的日常开发只需编译固件。仓库带有生成好的山体、分层表、场景包、菜单和字形，可以直接离线使用这些资源。首次下载工具链需要联网。下面的命令在仓库根目录、Windows x64 PowerShell 中执行，建议项目和临时目录使用较短的纯英文路径。

## 1. 固件

用 Python 3.12 建独立环境，安装 PlatformIO。项目固定了 espressif32 6.12.0 和 ESP-IDF 5.5.0。PlatformIO 的开发板名称用于选择 ESP32-S3 工具链，驱动和引脚只适配指定的微雪 2.16 英寸板。

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tools/requirements-build.txt
.\.venv\Scripts\python.exe tools/build_firmware.py --work-root C:\sf-temp
```

构建过程会核对三个场景包的长度和 SHA-256、根目录与板端资源的一致性、应用容量、镜像类型和分区表。输出在 `dist/payload/`，不会打开串口。镜像中含编译时间等字段，不同构建的 SHA-256 可以不同。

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

打包会嵌入公开版三份镜像、两份贡嘎场景文件、清单、授权声明和串口工具。构建末尾自动运行 EXE 的 `--self-test`，只检查 GUI、资源与校验，不执行刷机。模拟测试通过内存 Flash 调用 esptool 写入逻辑，不需要硬件。修改版本时同步更新镜像标识、文件名、GUI 版本号及分区约束。

## 3. 浏览器预览与渲染测试

开发时可用 Zig 0.14.1、Python、NumPy 和 FFmpeg 运行以下命令。Zig 可通过 PATH 或 ZIG 环境变量指定。测试使用主机模拟 TF 文件和设备，不需要实际开发板。

```powershell
python preview/build.py . -o dist/SnowFrame-Preview.html
python tests/predawn.py --output dist/dawn
python tests/scenecard.py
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

## 4. 地形与贴图

- `source/` 保存贡嘎投影、菜单图和预计算光照权重。用 NumPy 运行 `python pack_wide.py`、`python pack_meili.py` 可重建贡嘎远景与板载梅里。执行 python tools/pack_close.py，从现有投影表导出贡嘎近景。三份资源都同时放在根目录和 board/main。根目录的 GGWIDE.BIN 在 board/main 中叫 GGINSTALL.BIN。
- `bake_close.py` 从贡嘎投影重建近景，`bake_rose.py` 使用现有权重重建晨光调色板。需要 NumPy、SciPy，近景还需 Python 的 ziglang 包。
- `terrain/` 是梅里东壁离线地形处理代码。原始卫星影像、完整高程瓦片和数百 MB 中间缓存未放进 Git。数据源及时间见同目录 JSON，许可见 [第三方声明](../THIRD_PARTY.md)。深度重烘焙须另装 rasterio、pyproj、NumPy、SciPy、Numba 和 Pillow。
- 从根目录执行 `python terrain/fetch_dem.py`，在 terrain/optical 下执行 `python get_meili.py`。回到根目录，依次执行 terrain 下的 geometry.py、relief.py、plates.py、material.py、sun.py 和 light.py，再执行 pack_meili.py、bake_light.py 和 bake_rose.py。计算耗时和内存占用较大，需 Zig C++ 或 g++。数据源变化可能导致差异，重烘焙请在独立分支操作并更新有关校验值。这条完整地形重建流程未作为发布验收项。
