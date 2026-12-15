# 公用环境（runtime/common）

所有模型共用的东西放这里，不进每个模块的文件夹：
- Python 3.10/3.12 + PyTorch（CUDA 12.8+，5060 Ti 需新版 torch）+ OpenCV + numpy + Pillow + ffmpeg
- 每个模型自己的代码和依赖放 `modules/<模型>/`，权重放 `models/<模型>/`。
- 缺这个文件夹：所有 AI 页置灰，导入/导出/模板演示照常用。
