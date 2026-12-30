# SnowFrame 0.58 · 31 个雪山视角

[下载 Windows x64 安装器](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-Windows-x64.exe) · [TF 卡包](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-0.58-TF.zip) · [离线交互预览](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-Preview.html)

这次从昆布冰川开始。先靠近珠峰西脊，再拉远看完整的西南壁。沿途还有庞波切、丁波切与卡拉帕塔方向的山景。左滑选景，右滑看 30 秒的日照变化。

- 精修梅里、贡嘎近远景，新增 28 个视角。雪山按当地标准时和经纬度计算光照，时钟与天气保持独立。
- 梅里内置，外卡每次只加载当前机位。左滑进入 7 页选景菜单，用标题栏的箭头翻页。
- 电池供电静置 120 秒后息屏，暂停联网与传感器，空闲时允许轻睡眠。中键短按、触摸或接入供电可唤醒。保留后台音乐。
- [全部机位](https://github.com/LuoBoBo712/SnowFrame/blob/v0.58/scenes/README.md) · [16 秒操作演示](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/SnowFrame-UI.mp4) · [经典三景延时](https://github.com/LuoBoBo712/SnowFrame/releases/download/v0.58/Three-Scenes-30s.mp4)

## 安装与升级

仅适用于微雪 ESP32-S3-Touch-AMOLED-2.16。安装会替换板上系统，请先确认型号并妥善保存首次备份。Windows 安装器未签名，建议先核对 SHA256SUMS.txt。无板可下载 HTML 后在桌面浏览器打开，天气和电量均为演示值。

从 V0.53 升级请同时更新 TF 文件。用读卡器将所需 .BIN 放入 FAT32 卡根目录，或用安装器导出全部 30 个场景，建议预留 45 MB。新版贡嘎使用 GRCLOSE.BIN 和 GRWIDE.BIN，旧文件可以保留。没有 TF 卡也能使用内置梅里。公开包不含未确认分发许可的索松村实拍衍生场景。

本次通过 310 帧离线对照和 20 项安装器测试，公开构建尚未在实机刷写。电池待机电流待测。详见[测试记录](https://github.com/LuoBoBo712/SnowFrame/blob/v0.58/docs/TESTS.md)、[构建方法](https://github.com/LuoBoBo712/SnowFrame/blob/v0.58/docs/BUILD.md)和[第三方声明](https://github.com/LuoBoBo712/SnowFrame/blob/v0.58/THIRD_PARTY.md)。
