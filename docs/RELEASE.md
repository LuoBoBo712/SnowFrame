# SnowFrame 0.32 · 晨前粉光

第一次公开发布。把卡瓦格博和贡嘎装进一块 2.16 英寸 AMOLED 屏，轻轻倾斜就能看到山脊与云海的远近变化。

- **Windows 用户** 下载 SnowFrame-0.32-Windows-x64.exe，连接 [指定微雪开发板](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16) 后核对型号并安装。工具未签名，建议先核对 SHA256SUMS.txt。
- **没有硬件** 下载 SnowFrame-Preview.html，用浏览器离线打开。Three-Scenes-30s.mp4 可以同时观看三景的一天。
- **开发者** 下载源码或克隆仓库。原创建模脚本和固件按 MIT 发布，安装器采用 GPL-3.0-only。esptool-4.9.0.tar.gz 是安装器使用的第三方刷写库源码。

首次安装将替换原系统，自动在本机备份整片 Flash。备份可能含网络设置，请勿上传。TF 卡可选，不插卡可看贡嘎近景。插卡后可安装梅里和贡嘎远景，工具不会覆盖同名文件。 

已有 V0.32 画框通过实机演示。此次 EXE 完成启动自检和模拟 Flash 测试，尚未在新板上实刷。详见 [使用说明](https://github.com/LuoBoBo712/SnowFrame#readme) 和 [第三方声明](https://github.com/LuoBoBo712/SnowFrame/blob/main/THIRD_PARTY.md)。
