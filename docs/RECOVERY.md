# 备份与恢复

初次安装会替换原系统。使用安装工具首次安装或检测到引导不匹配时，会在本机 `%LOCALAPPDATA%\SnowFrame\Backups` 生成 `pre-snowframe-日期-时间.bin` 和同名 .sha256 文件。只有校验成功才继续写入。失败留下的 .partial 文件不能用于恢复。

请将最早的备份与实物一一对应。备份可能含 Wi-Fi 等设置，切勿发到 Issues、网盘或公开仓库。升级已有相同引导和分区的画框不会生成新的整片备份。TF 卡不在备份内。

## 高级操作

恢复会覆盖当前板载程序和配置。只对制作备份的那块板执行。先拔下其他开发板，确认端口。不要在启用加密或安全启动的板子上使用这些步骤。若手头没有来自该板的完整原厂备份，请联系厂商获取匹配的出厂固件。

以下命令使用 [构建文档](BUILD.md) 中安装器环境的 esptool 4.9.0。先修改串口和路径。脚本要求手动确认，只接受 16 MiB 且校验值一致的文件。保持稳定供电。

```powershell
$port = 'COM替换成实际编号'
$image = '替换成自己的完整备份绝对路径.bin'
$python = '.\installer\.venv\Scripts\python.exe'
if ($port -notmatch '^COM[0-9]+$') { throw '请核对端口' }
if ((Get-Item -LiteralPath $image -ErrorAction Stop).Length -ne 16777216) { throw '长度不符' }
$sum = [IO.Path]::ChangeExtension($image, '.sha256')
$expected = ((Get-Content -LiteralPath $sum -ErrorAction Stop -First 1) -split '\s+')[0]
if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $expected) { throw '校验不符' }
if ((Read-Host "覆盖 $port 上原板的全部 Flash？确认请输入 RESTORE") -cne 'RESTORE') { throw '已取消' }
& $python -m esptool --chip esp32s3 --port $port --baud 460800 write_flash 0x0 $image
if ($LASTEXITCODE) { throw '写入失败' }
```

本项目没有在新板上执行完整原厂系统恢复试验。
