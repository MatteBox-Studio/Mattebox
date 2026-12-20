# -*- coding: utf-8 -*-
"""utils3d.pt 最小 shim：只实现 MoGe v2.py 用到的两个函数。

坐标约定（读 vendored MoGe v2.py 调用处确认）：
  fx, fy = focal/2 * sqrt(1+ar^2)/ar, focal/2 * sqrt(1+ar^2)
  intrinsics = intrinsics_from_focal_center(fx, fy, 0.5, 0.5)
即内参是归一化图像坐标系：u、v ∈ [0, 1]（不是像素坐标），
主点在 (0.5, 0.5)，焦距以图像宽/高为单位。佐证：
geometry_torch.refine_depth_with_normal 里 uv 与 duv 都按
1/width、1/height 的归一化步长构造，再与同一套 intrinsics
求逆相乘。像素中心取 (i + 0.5) / W、(j + 0.5) / H。

depth_map_to_point_map 按针孔模型反投影：
  x = (u - cx) / fx * z，y = (v - cy) / fy * z，z = depth。
"""
from __future__ import annotations

import torch


def intrinsics_from_focal_center(fx, fy, cx, cy):
    """由焦距与主点拼内参矩阵 [[fx,0,cx],[0,fy,cy],[0,0,1]]。

    四个入参可为标量、0 维张量或同批形状的张量（如 v2.py 里
    fx/fy 是 (B,)，cx/cy 是 0 维 0.5），广播后返回 (..., 3, 3)。
    """
    parts = [torch.as_tensor(v) if not isinstance(v, torch.Tensor) else v
             for v in (fx, fy, cx, cy)]
    dtype = None
    device = None
    for part in parts:
        if part.is_floating_point():
            dtype = part.dtype
            device = part.device
            break
    if dtype is None:
        dtype = torch.get_default_dtype()
    parts = [part.to(device=device, dtype=dtype) for part in parts]
    fx, fy, cx, cy = torch.broadcast_tensors(*parts)
    zeros = torch.zeros_like(fx)
    ones = torch.ones_like(fx)
    row0 = torch.stack([fx, zeros, cx], dim=-1)
    row1 = torch.stack([zeros, fy, cy], dim=-1)
    row2 = torch.stack([zeros, zeros, ones], dim=-1)
    return torch.stack([row0, row1, row2], dim=-2)


def depth_map_to_point_map(depth, intrinsics=None, extrinsics=None):
    """深度图反投影成点图：depth (..., H, W) -> (..., H, W, 3)。

    intrinsics (..., 3, 3) 为归一化坐标内参（见模块头约定），
    批形状与 depth 的批形状广播。extrinsics 若给（..., 4, 4，
    相机到世界的变换），点图再变换到世界系：p_world = R p + t。
    """
    if intrinsics is None:
        raise ValueError(
            "depth_map_to_point_map 需要 intrinsics（归一化坐标内参）")
    height, width = depth.shape[-2], depth.shape[-1]
    batch_shape = torch.broadcast_shapes(depth.shape[:-2],
                                         intrinsics.shape[:-2])
    depth_b = torch.broadcast_to(depth, (*batch_shape, height, width))
    intr_b = torch.broadcast_to(intrinsics, (*batch_shape, 3, 3))
    fx = intr_b[..., 0, 0][..., None, None]
    fy = intr_b[..., 1, 1][..., None, None]
    cx = intr_b[..., 0, 2][..., None, None]
    cy = intr_b[..., 1, 2][..., None, None]
    u = (torch.arange(width, device=depth.device, dtype=depth.dtype)
         + 0.5) / width
    v = (torch.arange(height, device=depth.device, dtype=depth.dtype)
         + 0.5) / height
    x = (u - cx) / fx * depth_b
    y = (v[..., None] - cy) / fy * depth_b
    points = torch.stack([x, y, depth_b], dim=-1)
    if extrinsics is not None:
        extr_b = torch.broadcast_to(extrinsics, (*batch_shape, 4, 4))
        rotation = extr_b[..., :3, :3]
        translation = extr_b[..., :3, 3]
        points = torch.einsum("...ij,...hwj->...hwi", rotation, points)
        points = points + translation[..., None, None, :]
    return points
