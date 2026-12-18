# 卡瓦格博东壁与明永冰川光学底图

Contains modified Copernicus Sentinel data 2024

本目录保留 [Sentinel-2 COGs](https://registry.opendata.aws/sentinel-2-l2a-cogs/) 的 [单景目录记录](https://earth-search.aws.element84.com/v1/collections/sentinel-2-l2a/items/S2B_47RMM_20241227_0_L2A) 对应波段及 [Copernicus 使用条款](https://sentinels.copernicus.eu/documents/247904/690755/Sentinel_Data_Legal_Notice) 链接。拍摄于 2024 年 12 月 27 日北京时间 12 时 10 分，覆盖 16 × 16 公里。窗口中 SCL 20 米分类共有 640000 个像元，其中一个中概率云像元。SCL 首次读取仅保留统计值，未写入压缩包。

- meili_10m.npz 包含 red、green、blue 三个原生 10 米波段及双线性重采样至 10 米的原生 20 米 swir16。四个波段均为 1600 × 1600 的 float32 地表反射率。源景已应用 BOA 偏移，按 DN × 0.0001 解码。向阳陡坡雪面可超过 1。阴影区应避免仅按可见光亮度识别冰雪。
- meili_10m.json 记录波段、分辨率、太阳角、仿射变换与目录链接。坐标使用 EPSG 32647，数组左上角像元中心为东 462005 米、北 3153995 米。列向东，行向南，间距 10 米。
- meili_truecolor.png 为相同窗口的真彩浏览图，显示伽马为 2.25。光照烘焙请读取原始反射率。
- mingyong_guide.csv 为根据冬季影像和邻近 GLO-30 地形判读的构图参考点。其位置有目视误差，不能用于冰川测绘或划界。表中高程取自 GLO-30 插值，不能用于标称主峰海拔。

安装 numpy、rasterio 后在本目录运行 python get_meili.py --local-only 可从本地各波段缓存重建 NPZ 和元数据。运行 python truecolor.py 可重建浏览图。去掉 --local-only 可尝试重新下载缺少的源波段及 SCL。
