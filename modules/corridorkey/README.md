# CorridorKey 抠像模块（绿幕 / 蓝幕）

- 是什么：CorridorKey 神经网络绿幕/蓝幕抠像本体。输入原始
  画面（sRGB/Rec709 色域）+ 粗蒙版提示（AlphaHint，粗选
  跟踪的 mask 就行，粗糙即可），输出 straight 前景色 +
  线性 Alpha。只接本体，不接 GVM / VideoMaMa 粗蒙版生成器。
- 节点：节点图里「CorridorKey 抠像」（抠像分类），素材口接
  导入、粗蒙版口接粗选跟踪，前景/Alpha 口接导出或合成。
- 输出语义：fg 是已按去溢色强度（despill_strength）去溢色
  的前景，alpha 是已去小岛（despeckle）清理的 Alpha——和
  官方原始输出不同，是为了让参数真实生效。
- 幕色由模型决定：绿幕选 CorridorKey 绿幕模型，蓝幕选蓝幕
  模型，没有单独的幕色参数。
- 环境：Python 3.10+，`pip install -r requirements.txt`
  （torch==2.8.0 + CUDA 12.8、timm==1.0.26、safetensors、
  numpy、Pillow）。推理固定正方形拉伸到
  512/1024/2048 再缩放回原尺寸；2048 画质最好、显存最吃，
  显存不够降到 1024。
- 权重：放 `models/corridorkey/` 里，不放这里。绿/蓝各约
  399MB，在模型管理里自己下载（权重不随安装包分发）。
- 协议注意：CORRIDOR KEY LICENCE 1.0（CC BY-NC-SA 4.0 +
  附加条款），非商业使用、保留 CorridorKey 名称与署名，
  见 `LICENSE-CorridorKey.md`。
- 入口：`runner.py`。缺这个文件夹：只有 CorridorKey 节点
  跑不了（节点照常可见，下拉提示去模型管理），软件照常打开。
