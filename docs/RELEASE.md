# SnowFrame 0.53 · 跟手菜单与随身音乐

把画框转向夜空，看星点在山脊后缓缓移动。按住屏幕，上下左右四个菜单都能停在指尖的位置。想把画面留给雪山时，下滑收起播放器，音乐继续播放。

## 下载和安装

| 文件 | 用途 |
| --- | --- |
| SnowFrame-0.53-Windows-x64.exe | Windows 10 / 11 x64 单文件安装器，内含固件和两份 TF 资源 |
| SnowFrame-0.53-TF.zip | 使用读卡器把 GGCLOSE.BIN 和 GGWIDE.BIN 放在 FAT32 卡根目录 |
| SnowFrame-Preview.html | 下载后在浏览器中离线体验倾斜、选景、光照和时钟 |
| SnowFrame-UI.mp4 | 16 秒静音演示，展示四向拖动、松手回弹和播放列表 |
| Three-Scenes-30s.mp4 | 并排观看梅里、贡嘎近景、贡嘎远景的昼夜变化 |
| SHA256SUMS.txt | 下载文件的 SHA-256 校验值 |
| esptool-4.9.0.tar.gz | 安装器采用的第三方刷写库源码 |

仅适用 **微雪 ESP32-S3-Touch-AMOLED-2.16**。安装器未签名，请核对文件来源与校验值。首次安装会替换原系统，先在电脑上保存并校验完整备份。备份可能含个人设置，请妥善保管。

## 从 V0.32 升级

- 开机显示梅里雪山，不插卡也能使用。安装器的「导出 TF 场景」可以将两个贡嘎文件写入用户选定的文件夹。USB 刷机不会自动修改板上的 TF 卡。
- 旧版 GGWIDE.BIN 可继续使用。只需补上 GGCLOSE.BIN，旧 MEILI30.BIN 可以保留。左滑选景，场景在切换时才加载。
- 从顶边下滑设置亮度与网络，从底边上滑打开播放器，右滑打开 30 秒演示。拖动达到屏幕宽度或高度的 40% 即可完成操作，短拉会回到原位。
- 支持记忆五个 Wi-Fi 网络、音乐进度跳转、后台播放、单曲循环、列表循环和随机播放。音乐文件由用户自行提供。

公开版包含梅里和贡嘎三个视角。南迦巴瓦保留加载接口，未分发尚未确认授权的索松村实拍衍生素材。公开镜像经过独立构建和离线验证，手持设备上的测试使用同版开发固件。公开 EXE 尚未在新板上实刷。

[使用与构建说明](https://github.com/LuoBoBo712/SnowFrame/tree/v0.53#readme) · [测试记录](https://github.com/LuoBoBo712/SnowFrame/blob/v0.53/docs/TESTS.md) · [素材与许可](https://github.com/LuoBoBo712/SnowFrame/blob/v0.53/THIRD_PARTY.md)
