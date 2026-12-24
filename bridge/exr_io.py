# -*- coding: utf-8 -*-
"""EXR 读取与头信息（导入素材用）。

OpenCV 的 OpenEXR 编解码默认禁用，必须在首次 import cv2 之前
设置 OPENCV_IO_ENABLE_OPENEXR=1。桥入口 mattebox_bridge.py 已
提前设置；这里再 setdefault 一次，覆盖单独 import 本模块的
测试/脚本路径（cv2 已被别的模块先导入时只能靠桥入口那次）。
"""
from __future__ import annotations

import os
import struct

os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")

import numpy as np

_COMPRESSIONS = {
    0: "none", 1: "RLE", 2: "ZIPS", 3: "ZIP", 4: "PIZ",
    5: "PXR24", 6: "B44", 7: "B44A", 8: "DWAA", 9: "DWAB",
}
_PIXEL_TYPES = {0: "uint", 1: "half", 2: "float"}
# 头里可能标色彩空间的属性名（OpenImageIO / OCIO / 渲染器各写各的）。
_COLOR_KEYS = (
    "oiio:colorspace", "colorinteropid", "colorspace",
    "color_space", "ocio:colorspace", "arnold:colorspace",
)


def parse_exr_header(path):
    """只读 EXR 头：通道、压缩、尺寸、色彩标记。读不了返回 None。"""
    try:
        with open(path, "rb") as handle:
            data = handle.read(1 << 20)
    except OSError:
        return None
    if len(data) < 8 or data[:4] != b"\x76\x2f\x31\x01":
        return None
    info = {"channels": [], "compression": "", "attrs": {}}
    offset = 8
    try:
        while offset < len(data) and data[offset] != 0:
            end = data.index(b"\x00", offset)
            name = data[offset:end].decode("utf-8", "replace")
            offset = end + 1
            end = data.index(b"\x00", offset)
            kind = data[offset:end].decode("utf-8", "replace")
            offset = end + 1
            size = struct.unpack("<i", data[offset:offset + 4])[0]
            offset += 4
            value = data[offset:offset + size]
            offset += size
            if name == "channels":
                pos = 0
                while pos < len(value) and value[pos] != 0:
                    end = value.index(b"\x00", pos)
                    channel = value[pos:end].decode("utf-8", "replace")
                    pixel_type = struct.unpack(
                        "<i", value[end + 1:end + 5])[0]
                    info["channels"].append(
                        (channel, _PIXEL_TYPES.get(pixel_type, str(pixel_type))))
                    pos = end + 17  # null + type/pLinear/采样共 17 字节
            elif name == "compression" and value:
                info["compression"] = _COMPRESSIONS.get(
                    value[0], "code%d" % value[0])
            elif kind == "string":
                info["attrs"][name] = value.decode("utf-8", "replace")
            elif name == "dataWindow" and len(value) == 16:
                x0, y0, x1, y1 = struct.unpack("<4i", value)
                info["width"] = x1 - x0 + 1
                info["height"] = y1 - y0 + 1
    except (ValueError, struct.error, IndexError):
        return None
    return info


def detect_color_space(info):
    """从 EXR 头判断 linear / sRGB。返回 (space, 是否有明确标记)。

    没有标记时按 sRGB 处理（Hashimoto 的 song 素材就是无标记
    sRGB，重复转曲线会发灰）；界面上可手动改成 linear。
    """
    if not info:
        return "srgb", False
    attrs = {key.lower(): value for key, value in info.get("attrs", {}).items()}
    for key in _COLOR_KEYS:
        value = attrs.get(key, "").strip().lower()
        if not value:
            continue
        if any(token in value for token in (
                "linear", "lin_", "acescg", "scene", "raw")):
            return "linear", True
        if any(token in value for token in ("srgb", "rec709", "display")):
            return "srgb", True
    return "srgb", False


def header_summary(info):
    if not info:
        return "EXR 头读不出来（文件可能截断或不是 EXR）"
    channels = "、".join(
        "%s(%s)" % pair for pair in info["channels"]) or "无通道"
    return "通道 %s，压缩 %s，%sx%s" % (
        channels, info["compression"] or "未知",
        info.get("width", "?"), info.get("height", "?"))


def read_exr_rgba(path):
    """读 EXR 为 float32 RGBA（数值不截断，alpha 缺失补 1）。

    只认主层 R/G/B/A（或 Y 灰度）；多层 EXR 没有主 RGB 时
    明说通道列表，不静默拿别的层冒充画面。
    """
    info = parse_exr_header(path)
    names = {name for name, _ in (info or {}).get("channels", [])}
    if info and names and not ({"R", "G", "B"} <= names or "Y" in names):
        raise ValueError(
            "这张 EXR 没有主画面通道（R/G/B 或 Y）：%s。"
            "多层 EXR 请先在外面导出主层 RGB 再导入。" % header_summary(info))
    import cv2
    try:
        pixels = cv2.imdecode(
            np.fromfile(path, np.uint8), cv2.IMREAD_UNCHANGED)
    except (OSError, cv2.error):
        pixels = None
    if pixels is None:
        raise ValueError(
            "EXR 解码失败：%s。文件可能截断，或压缩/通道组合"
            "OpenCV 不支持。" % header_summary(info))
    pixels = pixels.astype(np.float32, copy=False)
    if pixels.ndim == 2:
        rgba = np.dstack([pixels, pixels, pixels,
                          np.ones_like(pixels)])
    elif pixels.shape[2] == 3:
        rgba = np.dstack([pixels[:, :, ::-1],
                          np.ones(pixels.shape[:2], np.float32)])
    elif pixels.shape[2] == 4:
        rgba = pixels[:, :, [2, 1, 0, 3]]
    else:
        raise ValueError(
            "EXR 通道数不支持：%s（%s）" % (pixels.shape, header_summary(info)))
    return np.ascontiguousarray(rgba, dtype=np.float32)
