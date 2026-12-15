# -*- coding: utf-8 -*-
"""备用抠像模块（RVM，Robust Video Matting）runner。

RVM 是商用安全的备选（GPL-3.0）：不用第一帧 mask，直接出 alpha，
速度最快，但复杂背景的画质不如 MatAnyone 2。
Phase 1 只做模块占位和依赖检查：视频读取/写入尚未接通，
跑起来会报清楚“Phase 2 再接”，不假装出结果。
依赖：torch + torchvision（见 requirements.txt）。
"""
from __future__ import annotations

import json
import os
import sys

# stdio 钉 UTF-8：Windows 默认 cp936 时中文 NDJSON 请求会崩桥/
# 乱码（桥协议是 UTF-8）。入口处 reconfigure，不靠环境变量。
for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass


def main():
    try:
        payload = json.load(sys.stdin)
    except ValueError:
        print("输入不是合法 JSON。", file=sys.stderr)
        sys.exit(1)
    if not isinstance(payload, dict):
        print("输入必须是一个 JSON 对象，收到的是：%s" % type(payload).__name__,
              file=sys.stderr)
        sys.exit(1)
    if payload.get("model_path") is not None and not isinstance(payload.get("model_path"), str):
        print("model_path 必须是文字路径，收到的是：%r" % (payload.get("model_path"),), file=sys.stderr)
        sys.exit(1)
    model_path = payload.get("model_path", "")
    if not os.path.isfile(model_path):
        print("RVM 权重不存在：%s\n去模型管理里下载对应模型再试。" % model_path,
              file=sys.stderr)
        sys.exit(1)
    print("RVM 分支的视频读取/写入尚未接通：先用 MatAnyone2，RVM 是 Phase 2。",
          file=sys.stderr)
    sys.exit(1)


if __name__ == "__main__":
    main()
