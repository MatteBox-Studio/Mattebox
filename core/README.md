# 基础内核（core/）

启动器 + 桥 + 模型管理下载器，很小，可以拷到 U 盘带去联网电脑。
- MatteBox.exe（C++ 界面，启动器）
- bridge/mattebox_bridge.py（Python 桥，QProcess + NDJSON）
- bridge/models_catalog.py（模型目录）
- bridge/download_manager.py（下载器：断点续传、并行、镜像切换、SHA256）
- bridge/trimap.py、bridge/exporters.py
- config.yaml（默认参数）

去联网电脑下载模型时，只拷 MatteBox.exe + core/，打开模型管理就能下，
下完把 models/ 文件夹拷回离线电脑。
