# -*- coding: utf-8 -*-
"""utils3d 最小 shim（MatteBox 自写，非官方 utils3d）。

PC 环境没有 utils3d（官方 requirements 里是 git 依赖，离线装不
了）。vendored MoGe 代码在 CorridorKey 2.0 路径上对 utils3d 的
实际需求只有顶层 import 能过：foundations 只调 moge.encoder，
从不调 MoGeModel.infer/forward；v2.py 里真正用到的
utils3d.pt.intrinsics_from_focal_center 与
depth_map_to_point_map 只出现在 infer() 里。geometry_torch /
geometry_numpy 也是顶层 import utils3d，其余函数
（sliding_window、uv_map 等）不在 CK2 调用链上。

所以这里只实现 pt 子模块的两个函数（数学见 pt.py），其余
utils3d API 故意不提供：真被调到会明确 AttributeError，
而不是拿近似实现假装跑通。
"""
from . import pt

__all__ = ["pt"]
