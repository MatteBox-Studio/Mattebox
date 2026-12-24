# -*- coding: utf-8 -*-
"""CorridorKey 2.0 抠像 runner：官方推理包的 MatteBox 适配层。

接口（与 modelzoo 主协调者约定）：
  run(payload: dict) -> {"fg": [路径...], "alpha": [路径...]}
  payload: model_id='corridorkey_v2'，model_path=主权重绝对路径
    （.../models/CorridorKey2.0/corridorkey_v2.safetensors），
    models_dir，image_files=[素材帧...]，
    mask_files=[粗蒙版帧...] 或 []（可选 hint，没有也能跑；
    只给 1 帧时作首帧 hint，与帧数相等时作全序列 hint），
    out_dir，params={despill_strength, auto_despeckle,
    despeckle_size, hint_quality}。
  输出 out_dir/fg_%04d.png（straight 去溢色前景 RGB）与
  alpha_%04d.png（灰度），失败抛 RuntimeError 中文说明，
  进度 print 到 stderr（PROGRESS <虚拟已跑> <2×帧数> corridorkey_v2
  <阶段文案> elapsed=<秒>，第一阶段占前 50%、逐帧出图占后 50%）。

实现：官方 corridorkey 包 + third_party/MoGe vendored 在同目录
ck2_vendor/（保留官方 LICENSE/THIRD_PARTY_NOTICES，不带
infer.py/run_interactive/scripts）。官方 runtime 期望 package_root
下 weights/、vfms/ 布局，MatteBox 权重在 models/CorridorKey2.0/
（含 foundations/ 三个基础模型），所以手动构造 RuntimePaths
逐项指向实际文件，package_root 指向 ck2_vendor（官方
prepare_runtime_environment 会把 package_root/third_party/MoGe
加进 sys.path，vendor 布局因此保持 third_party/MoGe）。

官方 run_inference 只出视频/EXR：monkeypatch
runtime.ThreadedVideoWriter 为 PNG 序列 writer，接 uint16 BGR
NHWC 批次逐帧落盘。注意官方 fg 输出本身不去溢色（despill 只
作用于 cutout/checker），MatteBox 的 fg 要写去溢色后的 straight
前景，所以 writer 里按官方同款亮度保持式公式（绿通道超出红蓝
平均的部分削掉、能量对半分给红蓝，与 modules/corridorkey/
corridorkey_post.despill 口径一致）对 fg 做 despill，
despill_strength 同时传给官方 InferenceConfig（进官方 settings
日志）。alpha 在 writer 里按 despeckle 参数做连通域去小岛
（复用 corridorkey_post.clean_matte_with_warning 口径）。

官方代码大量 print 到 stdout，runner 协议 stdout 最后一行是
JSON，所以官方调用全程把 stdout 重定向到 stderr。
"""
from __future__ import annotations

import contextlib
import importlib.util
import math
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

_VENDOR_DIR = Path(__file__).resolve().parent / "ck2_vendor"
_FRAME_EXTS = (".png", ".jpg", ".jpeg")
_RVM_NAME = "pretrain_rvm_small16_256_204031069.npz"


def _progress(done, total, stage="", elapsed=None):
    # PROGRESS 协议向后兼容扩展：第 5 个 token 是阶段文案（无空格），
    # 第 6 个是 elapsed=<秒>；桥 task_control 解析后把 stage 转给界面
    # 状态栏，已用时界面另有 timingSuffix 显示，这里留作日志证据。
    line = "PROGRESS %d %d corridorkey_v2" % (done, total)
    if stage:
        line += " " + stage
        if elapsed is not None:
            line += " elapsed=%.1f" % elapsed
    print(line, file=sys.stderr, flush=True)


class _ProgressMapper:
    """把 CorridorKey 2.0 两阶段并入一条整体进度（虚拟总量 2×帧数）。

    第一阶段（RVM/基础模型预处理 + Hann 窗口）占前 50%，逐帧出图
    （writer）占后 50%：virtual = T×(stage1_frac + writer_frac)。
    低显存模式两阶段先后跑，进度先走 0→T 再走 T→2T；非低显存
    交错出帧时两项一起涨，仍单调、终点 2T=100%。
    第一阶段内部三小段按权重分（RVM 15% / 基础模型 35% / Hann
    窗口 50%）；某小段不跑（如非低显存无基础模型预处理）时，
    在下一小段首次上报时判定缺席并把权重按比例摊给其余小段，
    保证第一阶段跑完正好满格。进度只增不减。
    """

    _WEIGHTS = {"rvm": 0.15, "foundations": 0.35, "stage1": 0.50}
    _LABELS = {"rvm": "预处理·RVM", "foundations": "预处理·基础模型",
               "stage1": "预处理·第一阶段"}

    def __init__(self, total):
        self.total = max(1, int(total))
        self.virtual_total = 2 * self.total
        self._frac = {k: 0.0 for k in self._WEIGHTS}
        self._seen = set()
        self._absent = set()
        self._writer_frac = 0.0
        self._last_virtual = 0
        self._started = time.monotonic()

    def _stage1_frac(self):
        weight_sum = sum(w for k, w in self._WEIGHTS.items()
                         if k not in self._absent)
        if weight_sum <= 0:
            return 1.0
        return min(1.0, sum(self._WEIGHTS[k] * self._frac[k]
                            for k in self._WEIGHTS
                            if k not in self._absent) / weight_sum)

    def _emit(self, label):
        stage1 = self._stage1_frac()
        virtual = int(round(self.total * (stage1 + self._writer_frac)))
        virtual = max(self._last_virtual,
                      min(self.virtual_total, virtual))
        self._last_virtual = virtual
        _progress(virtual, self.virtual_total, label,
                  time.monotonic() - self._started)
        return virtual

    def emit_initial(self):
        self._emit("加载模型")

    def stage1(self, stage, done, total):
        """vendor runtime 三个循环的回调：(小段名, 已完成, 总量)。"""
        if stage not in self._WEIGHTS or total <= 0:
            return
        # 小段顺序固定 rvm → foundations → stage1；后面的先上报，
        # 说明前面的没跑（缺席），权重摊给其余小段。
        order = list(self._WEIGHTS)
        for earlier in order[:order.index(stage)]:
            if earlier not in self._seen:
                self._absent.add(earlier)
        self._seen.add(stage)
        self._frac[stage] = max(self._frac[stage],
                                min(1.0, done / float(total)))
        if self._writer_frac > 0 and self._stage1_frac() < 1.0:
            label = "预处理+逐帧出图"
        else:
            label = self._LABELS[stage]
        self._emit(label)

    def writer(self, done_frames):
        self._writer_frac = max(
            self._writer_frac,
            min(1.0, done_frames / float(self.total)))
        label = ("预处理+逐帧出图"
                 if self._stage1_frac() < 1.0 else "逐帧出图")
        self._emit(label)

    def finish(self):
        self._frac = {k: 1.0 for k in self._WEIGHTS}
        self._writer_frac = 1.0
        self._emit("逐帧出图")


def _check_number(params, key, default, lo, hi, label):
    value = params.get(key, default)
    if isinstance(value, bool):
        raise RuntimeError("%s 不能是布尔值，收到的是：%r" % (key, value))
    try:
        value = float(value)
    except (TypeError, ValueError, OverflowError):
        raise RuntimeError("%s 不是数字：%r" % (key, params.get(key)))
    if not math.isfinite(value) or not lo <= value <= hi:
        raise RuntimeError(
            "%s 只能在 %s 到 %s 之间，收到的是：%s" % (label, lo, hi, value))
    return value


def _validate_payload(payload):
    if not isinstance(payload, dict):
        raise RuntimeError("payload 必须是字典，收到的是：%s"
                           % type(payload).__name__)
    model_id = payload.get("model_id", "corridorkey_v2")
    if model_id != "corridorkey_v2":
        raise RuntimeError("ck2_runner 只跑 corridorkey_v2，收到 model_id=%r"
                           % (model_id,))
    image_files = payload.get("image_files")
    if (not isinstance(image_files, list) or not image_files
            or not all(isinstance(f, str) for f in image_files)):
        raise RuntimeError("素材序列一帧都没有：检查上游节点跑完没有，"
                           "image_files 对不对。")
    for path in image_files:
        if not os.path.isfile(path):
            raise RuntimeError("素材帧文件不存在：%s\n先重跑上游节点补齐再抠。"
                               % path)
    mask_files = payload.get("mask_files") or []
    if (not isinstance(mask_files, list)
            or not all(isinstance(f, str) for f in mask_files)):
        raise RuntimeError("mask_files 必须是路径列表或空列表，收到的是：%r"
                           % (payload.get("mask_files"),))
    for path in mask_files:
        if not os.path.isfile(path):
            raise RuntimeError("粗蒙版帧文件不存在：%s\n先重跑上游节点补齐再抠。"
                               % path)
    if mask_files and len(mask_files) not in (1, len(image_files)):
        raise RuntimeError(
            "素材 %d 帧、粗蒙版 %d 帧：hint 要么不给、要么给 1 帧（首帧 "
            "hint）、要么和素材等帧数（全序列 hint），不能逐帧错位配对。"
            % (len(image_files), len(mask_files)))
    out_dir = payload.get("out_dir")
    if not out_dir or not isinstance(out_dir, str):
        raise RuntimeError("没给输出目录（out_dir）。")
    if os.path.exists(out_dir) and not os.path.isdir(out_dir):
        raise RuntimeError("输出目录（out_dir）指向的是一个文件，不是文件夹：%s\n"
                           "换一个文件夹再跑。" % out_dir)
    params = payload.get("params") or {}
    if not isinstance(params, dict):
        raise RuntimeError("params 必须是字典，收到的是：%r" % (params,))
    despill = _check_number(params, "despill_strength", 0.5, 0.0, 1.0,
                            "去溢色强度")
    hint_quality = _check_number(params, "hint_quality", 0.95, 0.0, 1.0,
                                 "hint 信任度")
    auto_despeckle = params.get("auto_despeckle", True)
    if not isinstance(auto_despeckle, bool):
        raise RuntimeError("auto_despeckle 必须是开/关（true/false），"
                           "收到的是：%r" % (auto_despeckle,))
    despeckle_size = params.get("despeckle_size", 400)
    if isinstance(despeckle_size, bool) or (
            isinstance(despeckle_size, float)
            and not despeckle_size.is_integer()):
        raise RuntimeError("despeckle_size 必须是整数，收到的是：%r"
                           % (despeckle_size,))
    try:
        despeckle_size = int(despeckle_size)
    except (TypeError, ValueError, OverflowError):
        raise RuntimeError("despeckle_size 不是数字：%r"
                           % (params.get("despeckle_size"),))
    if not 0 <= despeckle_size <= 1000000:
        raise RuntimeError("去小岛面积只能在 0 到 1000000 之间，收到的是：%d"
                           % despeckle_size)
    # ---- 2026-12-23 参数补全（默认值=补全前实际行为）----
    def _enum(key, default, allowed, label):
        value = params.get(key, default)
        if isinstance(value, (int, float)) and not isinstance(value, bool):
            value = "%g" % value
        if isinstance(value, bool) and key == "low_gpu_memory":
            value = "on" if value else "off"
        if value not in allowed:
            raise RuntimeError(
                "%s（%s）只能是 %s，收到的是：%r"
                % (label, key, "/".join(allowed), params.get(key)))
        return value
    def _bool(key, default, label):
        value = params.get(key, default)
        if not isinstance(value, bool):
            raise RuntimeError(
                "%s（%s）必须是开/关（true/false），收到的是：%r"
                % (label, key, value))
        return value
    time_awareness = _enum(
        "time_awareness", "auto",
        ("auto", "1", "2", "4", "8", "24", "48", "80"), "时间感知帧数")
    low_gpu_memory = _enum(
        "low_gpu_memory", "auto", ("auto", "on", "off"), "低显存模式")
    internal_resolution = float(_enum(
        "internal_resolution", "1", ("1", "0.75", "0.5", "0.25"),
        "内部分辨率"))
    internal_hint_strength = _check_number(
        params, "internal_hint_strength", 0.95, 0.0, 1.0, "内部提示强度")
    carry_hint = _bool("carry_hint", True, "内部提示传递")
    despill_color = _enum(
        "despill_color", "auto", ("auto", "green", "blue"), "去溢色颜色")
    output_mode = _enum(
        "output_mode", "straight",
        ("straight", "premultiplied", "matte", "original"), "前景输出方式")
    linearize_output = _bool("linearize_output", False, "输出线性化")
    original_passthrough = _bool(
        "original_passthrough", False, "原图直通")
    input_is_linear = _bool("input_is_linear", False, "输入是线性光")
    # 输出=输入目录且文件名撞上 fg_/alpha_ 时会边读边毁输入，先拒绝。
    inputs = {os.path.normcase(os.path.realpath(f))
              for f in image_files + mask_files}
    for i in range(len(image_files)):
        for name in ("fg_%04d.png" % i, "alpha_%04d.png" % i):
            dest = os.path.join(out_dir, name)
            if os.path.normcase(os.path.realpath(dest)) in inputs:
                raise RuntimeError(
                    "输出会覆盖输入帧：%s\n输出目录和素材/粗蒙版在同一个"
                    "文件夹、文件名又撞上（fg_/alpha_），换一个输出目录再跑。"
                    % dest)
    return {
        "image_files": image_files,
        "mask_files": mask_files,
        "out_dir": out_dir,
        "despill_strength": despill,
        "hint_quality": hint_quality,
        "auto_despeckle": auto_despeckle,
        "despeckle_size": despeckle_size,
        "time_awareness": time_awareness,
        "low_gpu_memory": low_gpu_memory,
        "internal_resolution": internal_resolution,
        "internal_hint_strength": internal_hint_strength,
        "carry_hint": carry_hint,
        "despill_color": despill_color,
        "output_mode": output_mode,
        "linearize_output": linearize_output,
        "original_passthrough": original_passthrough,
        "input_is_linear": input_is_linear,
    }

# ---- 自动档解析（2026-12-23）：面板显示与实际运行同源 ----
# 时间感知/低显存都 auto 时，原来靠 vendor apply_auto_vram 在
# 模型加载后按空闲显存选 hann 窗口，面板只能写「自动」，用户
# 看不见具体选了几帧/低显存开没开。把 vendor runtime 的
# select_vram_profile 表格与算法原样搬到这里做唯一解析函数：
# runner 运行前调它定 hann_chunk/low_vram（不再开 auto_vram，
# 日志打的就是解析值），桥 corridorKeyAuto 查询也调它给面板
# 显示，两边同源不会对不上。vendor 升级改了表格/算法时，
# tests/test_ck_auto_contract.py 会拿 vendor 源码逐项比对报警，
# 到时把这里同步更新。预算口径与 vendor 一致：空闲显存 +
# 本进程已保留显存（模型加载前后这个和基本不变）。
_VRAM_PEAK_GB = {
    False: ((8, 24, 48, 80), (
        (0.98, (6.19, 7.52, 9.77, 12.89)),
        (2.21, (7.50, 11.33, 18.66, 24.89)),
        (3.93, (9.06, 14.78, 23.92, 33.19)),
        (8.36, (13.94, 25.96, 45.15, 70.45)),
    )),
    True: ((1, 2, 4, 8, 24, 48, 80), (
        (0.98, (2.71, 2.78, 2.94, 3.25, 4.54, 6.57, 9.50)),
        (2.21, (2.80, 2.97, 3.35, 4.12, 7.69, 13.20, 20.56)),
        (3.93, (2.92, 3.23, 3.85, 5.09, 10.09, 17.57, 27.75)),
        (8.36, (3.25, 3.92, 5.28, 8.38, 20.78, 39.66, 64.65)),
    )),
}
_VRAM_MARGIN_SCALE = 1.1
_VRAM_MARGIN_GB = 0.3
# 任一手动时未手动项的参考值（参数补全时定的 16GB/4K 口径）。
_AUTO_FALLBACK_CHUNK = 8


def _vram_interp(x, points):
    points = list(points)
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        if x <= x1 or (x1, y1) == points[-1]:
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0)
    return points[0][1]


def _estimate_peak_vram_gb(megapixels, frames, low_vram):
    chunks, rows = _VRAM_PEAK_GB[low_vram]
    frames = max(frames, chunks[0])
    per_chunk = [
        max(_vram_interp(megapixels,
                         [(mp, peaks[i]) for mp, peaks in rows]),
            rows[0][1][i])
        for i in range(len(chunks))
    ]
    return _vram_interp(frames, zip(chunks, per_chunk))


def _select_vram_profile(shape_hw, num_frames, budget_gb):
    """与 vendor select_vram_profile 同算法：装得下的最大窗口。

    返回 (hann_chunk, hann_stride, low_vram, 预估峰值GB)。"""
    megapixels = shape_hw[0] * shape_hw[1] / 1e6
    estimate = 0.0
    for chunk in reversed(_VRAM_PEAK_GB[True][0]):
        for low_vram in (False, True):
            if chunk not in _VRAM_PEAK_GB[low_vram][0]:
                continue
            estimate = _estimate_peak_vram_gb(
                megapixels, min(chunk, num_frames), low_vram)
            if estimate * _VRAM_MARGIN_SCALE + _VRAM_MARGIN_GB <= budget_gb:
                return chunk, max(1, chunk // 2), low_vram, estimate
    return 1, 1, True, estimate


def model_shape_hw(width, height, internal_resolution=1.0):
    """素材尺寸 → 模型实际输入尺寸（vendor probe 同口径）。

    scaled_hw 按内部分辨率缩放，再 ceil 到 shape_quantum=128
    的倍数（padding 后尺寸），auto_vram 估显存用的就是这个。"""
    scale = float(internal_resolution)
    if scale <= 0:
        raise RuntimeError("内部分辨率必须大于 0，收到的是：%r"
                           % (internal_resolution,))
    h_model = max(1, int(round(int(height) * scale)))
    w_model = max(1, int(round(int(width) * scale)))
    return (max(128, ((h_model + 127) // 128) * 128),
            max(128, ((w_model + 127) // 128) * 128))


def gpu_budget_gb():
    """当前可用显存预算（GB），口径同 vendor apply_auto_vram。

    没 CUDA/读不到回 None，调用方明说显示不了，不编数字。"""
    try:
        import torch
        if not torch.cuda.is_available():
            return None
        free_bytes, _total = torch.cuda.mem_get_info()
        return (free_bytes + torch.cuda.memory_reserved()) / 2**30
    except Exception:
        return None


def resolve_ck2_auto(time_awareness="auto", low_gpu_memory="auto",
                     width=None, height=None, frame_count=0,
                     internal_resolution=1.0, budget_gb=None):
    """时间感知/低显存自动档 → 具体值（面板与 runner 共用）。

    两者都 auto：按素材模型尺寸+帧数+显存预算选窗（vendor
    算法）；缺素材尺寸/帧数/预算时 hann_chunk/low_vram 回
    None、文案写清连上素材后显示，不猜。任一手动：未手动项
    取参考值（8 帧/低显存开，与参数补全后行为一致）。
    手动档文案回 None，面板不显示自动值。"""
    def _norm(value, allowed, label):
        if isinstance(value, bool):
            value = "on" if value else "off"
        elif isinstance(value, (int, float)):
            value = "%g" % value
        if value not in allowed:
            raise RuntimeError(
                "%s只能是 %s，收到的是：%r"
                % (label, "/".join(allowed), value))
        return value

    time_awareness = _norm(
        time_awareness,
        ("auto", "1", "2", "4", "8", "24", "48", "80"), "时间感知帧数")
    low_gpu_memory = _norm(
        low_gpu_memory, ("auto", "on", "off"), "低显存模式")
    result = {
        "time_awareness": time_awareness,
        "low_gpu_memory": low_gpu_memory,
        "hann_chunk": None, "hann_stride": None, "low_vram": None,
        "budget_gb": None, "estimate_gb": None, "shape_hw": None,
        "time_label": None, "low_label": None, "reason": "",
    }
    if time_awareness != "auto" and low_gpu_memory != "auto":
        result["hann_chunk"] = int(time_awareness)
        result["hann_stride"] = max(1, result["hann_chunk"] // 2)
        result["low_vram"] = low_gpu_memory == "on"
        return result
    if time_awareness == "auto" and low_gpu_memory != "auto":
        result["hann_chunk"] = _AUTO_FALLBACK_CHUNK
        result["hann_stride"] = _AUTO_FALLBACK_CHUNK // 2
        result["low_vram"] = low_gpu_memory == "on"
        result["time_label"] = "自动（当前 %d 帧）" % _AUTO_FALLBACK_CHUNK
        return result
    if low_gpu_memory == "auto" and time_awareness != "auto":
        result["hann_chunk"] = int(time_awareness)
        result["hann_stride"] = max(1, result["hann_chunk"] // 2)
        result["low_vram"] = True
        result["low_label"] = "自动（当前开启）"
        return result
    # 两者都 auto：要素材尺寸+帧数+显存预算才能选窗。
    if not width or not height or not frame_count:
        result["time_label"] = "自动（连上素材后显示）"
        result["low_label"] = "自动（连上素材后显示）"
        result["reason"] = "还没连上素材/素材没打开，不知道分辨率和帧数"
        return result
    if budget_gb is None:
        budget_gb = gpu_budget_gb()
    if budget_gb is None:
        result["time_label"] = "自动（读不到显存）"
        result["low_label"] = "自动（读不到显存）"
        result["reason"] = "没检测到可用 CUDA 显存"
        return result
    shape_hw = model_shape_hw(width, height, internal_resolution)
    chunk, stride, low_vram, estimate = _select_vram_profile(
        shape_hw, int(frame_count), float(budget_gb))
    result.update({
        "hann_chunk": chunk, "hann_stride": stride,
        "low_vram": low_vram, "budget_gb": round(float(budget_gb), 2),
        "estimate_gb": round(estimate, 2),
        "shape_hw": [shape_hw[0], shape_hw[1]],
        "time_label": "自动（当前 %d 帧）" % chunk,
        "low_label": "自动（当前%s）" % ("开启" if low_vram else "关闭"),
    })
    return result


def _resolve_weight_paths(payload):
    """主权重 + foundations 三件套的实际路径，缺哪件中文报清。"""
    model_path = payload.get("model_path") or ""
    if not model_path or not os.path.isfile(model_path):
        models_dir = payload.get("models_dir") or ""
        candidate = os.path.join(models_dir, "CorridorKey2.0",
                                 "corridorkey_v2.safetensors")
        if models_dir and os.path.isfile(candidate):
            model_path = candidate
        else:
            raise RuntimeError(
                "CorridorKey 2.0 主权重不存在：%s\n权重应放在 "
                "models/CorridorKey2.0/corridorkey_v2.safetensors"
                "（约2.66GB），去模型管理里确认下载完整再试。"
                % (model_path or candidate))
    base = Path(model_path).resolve().parent
    stats = base / "foundation_stats.safetensors"
    if not stats.is_file() and (base / "foundation_stats.pt").is_file():
        stats = base / "foundation_stats.pt"
    paths = {
        "weights": Path(model_path).resolve(),
        "foundation_stats": stats,
        "cradio_dir": base / "foundations" / "cradio" / "C-RADIOv4-SO400M",
        "moge_checkpoint": base / "foundations" / "moge" / "model.pt",
        "rvm_ckpt": base / "foundations" / "rvm" / _RVM_NAME,
    }
    labels = {
        "foundation_stats": "基础模型统计 foundation_stats.safetensors",
        "cradio_dir": "C-RADIO 基础模型目录 foundations/cradio/"
                      "C-RADIOv4-SO400M",
        "moge_checkpoint": "MoGe 基础模型 foundations/moge/model.pt",
        "rvm_ckpt": "RVM 基础模型 foundations/rvm/" + _RVM_NAME,
    }
    missing = ["%s（%s）" % (labels[k], paths[k])
               for k in labels if not paths[k].exists()]
    if missing:
        raise RuntimeError(
            "CorridorKey 2.0 权重不全，缺：\n  " + "\n  ".join(missing)
            + "\n2.0 是主权重 + C-RADIO/MoGe/RVM 三个基础模型一起跑的，"
              "缺一不可；把 models/CorridorKey2.0 补齐再试。")
    return paths


def _check_vendor():
    needed = [
        _VENDOR_DIR / "corridorkey" / "runtime.py",
        _VENDOR_DIR / "third_party" / "MoGe" / "moge" / "model" / "v2.py",
        _VENDOR_DIR / "third_party" / "MoGe" / "utils3d" / "__init__.py",
    ]
    missing = [str(p) for p in needed if not p.is_file()]
    if missing:
        raise RuntimeError(
            "CorridorKey 2.0 官方推理代码没装好（vendored 代码缺失）：\n  "
            + "\n  ".join(missing)
            + "\n官方代码应 vendored 在 modules/modelzoo/ck2_vendor/"
              "（corridorkey 包 + third_party/MoGe），补齐模块文件再试。")


def _load_despeckle():
    """复用 modules/corridorkey/corridorkey_post 的去小岛口径。

    按文件路径加载，不依赖包结构；加载不到返回 None，writer 里
    退到 OpenCV 连通域（面积阈值同口径，安全区用膨胀+高斯近似）。
    """
    post_path = (Path(__file__).resolve().parent.parent
                 / "corridorkey" / "corridorkey_post.py")
    if not post_path.is_file():
        return None
    try:
        spec = importlib.util.spec_from_file_location(
            "_mattebox_corridorkey_post", str(post_path))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module.clean_matte_with_warning
    except Exception:
        return None


def _despeckle_fallback(alpha, area_threshold):
    """无 corridorkey_post 时的 OpenCV 版去小岛，返回 (alpha, 警告)。"""
    import cv2
    import numpy as np
    if area_threshold <= 1:
        return alpha, ""
    binary = (alpha > 0.5).astype(np.uint8)
    if not binary.any():
        return alpha, ""
    count, labels, stats, _ = cv2.connectedComponentsWithStats(
        binary, connectivity=8)
    keep = [i for i in range(1, count)
            if stats[i, cv2.CC_STAT_AREA] >= area_threshold]
    if len(keep) == count - 1:
        return alpha, ""
    if not keep:
        biggest = int(stats[1:, cv2.CC_STAT_AREA].max()) if count > 1 else 0
        return np.zeros_like(alpha), (
            "去小岛把整幅主体都清掉了：这帧最大的连通块只有 %d 像素，"
            "小于去小岛面积阈值 %d，alpha 已全透明。把去小岛面积调小"
            "（或关掉自动去小岛）再跑。" % (biggest, area_threshold))
    keep_mask = np.isin(labels, keep).astype(np.float32)
    zone = cv2.dilate(keep_mask, np.ones((51, 51), np.uint8))
    zone = cv2.GaussianBlur(zone, (11, 11), 0)
    return alpha * np.clip(zone, 0.0, 1.0), ""


def _despill_green(rgb, strength):
    """亮度保持式去绿溢：官方 _despill_average_srgb 同款公式。

    rgb: HxWx3 float 0-1（sRGB）。绿超出红蓝平均的部分削掉，
    能量对半分给红蓝，总亮度不变；strength 0=不动，1=全去。
    """
    import numpy as np
    if strength <= 0.0:
        return rgb
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    spill = np.maximum(g - (r + b) * 0.5, 0.0)
    full = np.stack([r + spill * 0.5, g - spill, b + spill * 0.5], axis=-1)
    if strength >= 1.0:
        return full
    return rgb * (1.0 - strength) + full * strength


def _despill(rgb, strength, color):
    """去溢色：color=green/blue（auto 在调用方已解析成 green）。"""
    import numpy as np
    if strength <= 0.0:
        return rgb
    channel = 2 if color == "blue" else 1
    others = [i for i in (0, 1, 2) if i != channel]
    screen = rgb[..., channel]
    a, b = rgb[..., others[0]], rgb[..., others[1]]
    spill = np.maximum(screen - (a + b) * 0.5, 0.0)
    full = np.empty_like(rgb)
    full[..., channel] = screen - spill
    full[..., others[0]] = a + spill * 0.5
    full[..., others[1]] = b + spill * 0.5
    if strength >= 1.0:
        return full
    return rgb * (1.0 - strength) + full * strength


def _srgb_to_linear(rgb):
    import numpy as np
    x = np.clip(rgb, 0.0, 1.0)
    return np.where(x <= 0.04045, x / 12.92,
                    np.power((x + 0.055) / 1.055, 2.4))


def _apply_output(rgb, alpha, original, output_mode,
                  linearize_output, original_passthrough):
    """前景口输出变换（2026-12-23）：原图直通 -> 输出方式 -> 线性化。
    rgb/alpha/original 均为 float 0-1；默认 straight+关+关时原样返回。
    alpha/original 只在对应开关需要时才传（None 表示不需要）。"""
    import numpy as np
    out = rgb
    if original_passthrough:
        mask = (alpha > 0.95)[..., None]
        out = np.where(mask, original, out)
    if output_mode == "premultiplied":
        out = out * alpha[..., None]
    elif output_mode == "matte":
        out = np.repeat(alpha[..., None], 3, axis=-1)
    elif output_mode == "original":
        out = original
    if linearize_output:
        out = _srgb_to_linear(out)
    return np.clip(out, 0.0, 1.0)


class _PngSequenceWriter:
    """顶替官方 ThreadedVideoWriter：uint16 BGR 批次逐帧写 PNG。

    官方按输出名拼路径（<clip>_alpha.mp4 / <clip>_fg.mp4）传进来，
    这里只从文件名认是哪一路，实际写到 out_dir 的
    fg_%04d.png / alpha_%04d.png。同步写盘（stage2 逐帧产出，
    PNG 压缩 level=1 不堵推理），release 时校验帧数。
    """

    def __init__(self, path, fps, size, cfg, *, channels=3, color_trc=None,
                 state, total):
        stem = os.path.splitext(os.path.basename(str(path)))[0].lower()
        if stem.endswith("_alpha"):
            self.kind = "alpha"
        elif stem.endswith("_fg"):
            self.kind = "fg"
        else:
            raise RuntimeError("CorridorKey 2.0 内部输出名认不出来：%s" % path)
        self.state = state
        self.total = total
        self.index = 0

    def write(self, frame):
        self.write_many(frame[None])

    def write_many(self, frames):
        import numpy as np
        from PIL import Image
        arr = np.asarray(frames)
        if arr.ndim != 4 or arr.shape[-1] != 3 or arr.dtype != np.uint16:
            raise RuntimeError(
                "CorridorKey 2.0 内部帧格式不对：期望 NHWC uint16 BGR，"
                "收到 shape=%s dtype=%s" % (arr.shape, arr.dtype))
        for frame in arr:
            i = self.index
            if i >= self.total:
                raise RuntimeError(
                    "CorridorKey 2.0 输出帧数超过素材帧数 %d，内部状态错乱，"
                    "重启软件再试。" % self.total)
            if self.kind == "alpha":
                # 官方 alpha 是灰度扩成 BGR 三通道，取任一通道转 8 位。
                alpha = frame[..., 0].astype(np.float32) / 65535.0
                if self.state["auto_despeckle"]:
                    clean = self.state["clean_matte"]
                    if clean is not None:
                        alpha, warning = clean(
                            alpha, self.state["despeckle_size"])
                    else:
                        alpha, warning = _despeckle_fallback(
                            alpha, self.state["despeckle_size"])
                    if warning:
                        note = "第 %d 帧：%s" % (i, warning)
                        if note not in self.state["warnings"]:
                            self.state["warnings"].append(note)
                if self.state.get("need_alpha"):
                    # fg 写出时要同帧 alpha（预乘/Matte/原图直通）；
                    # vendor 先写 alpha 批再写 fg 批，缓存到 fg 消费。
                    self.state["alpha_cache"][i] = alpha
                out = np.clip(np.round(alpha * 255.0), 0, 255).astype(np.uint8)
                dest = os.path.join(self.state["out_dir"],
                                    "alpha_%04d.png" % i)
                Image.fromarray(out).save(dest, compress_level=1)
                self.state["alpha"][i] = dest
            else:
                # BGR -> RGB float，despill 后按输出方式写前景口。
                rgb = frame[..., ::-1].astype(np.float32) / 65535.0
                rgb = _despill(rgb, self.state["despill_strength"],
                               self.state["despill_color"])
                if (self.state["output_mode"] != "straight"
                        or self.state["original_passthrough"]
                        or self.state["linearize_output"]):
                    alpha = self.state["alpha_cache"].pop(i, None)
                    if alpha is None and (
                            self.state["output_mode"] in
                            ("premultiplied", "matte")
                            or self.state["original_passthrough"]):
                        raise RuntimeError(
                            "CorridorKey 2.0 内部顺序错：第 %d 帧前景"
                            "先于 Alpha 写出，输出方式需要同帧 Alpha；"
                            "重启软件再试。" % i)
                    original = None
                    if (self.state["output_mode"] == "original"
                            or self.state["original_passthrough"]):
                        with Image.open(
                                self.state["image_files"][i]) as _img:
                            original = (np.asarray(
                                _img.convert("RGB"), dtype=np.float32)
                                / 255.0)
                    rgb = _apply_output(
                        rgb, alpha, original, self.state["output_mode"],
                        self.state["linearize_output"],
                        self.state["original_passthrough"])
                out = np.clip(np.round(rgb * 255.0), 0, 255).astype(np.uint8)
                dest = os.path.join(self.state["out_dir"], "fg_%04d.png" % i)
                Image.fromarray(out).save(dest, compress_level=1)
                self.state["fg"][i] = dest
                self.state["progress_mapper"].writer(i + 1)
            self.index += 1

    def release(self):
        # 不在这里抛帧数错误：官方在 finally 里 release，抛错会
        # 掩盖推理的原始错误。帧数由 run() 末尾统一校验。
        if self.index != self.total:
            print("corridorkey_v2: %s 写出 %d/%d 帧"
                  % (self.kind, self.index, self.total),
                  file=sys.stderr, flush=True)


def _stage_frames(files, dest_dir):
    """素材帧硬链接（跨盘退复制）到临时目录，按顺序 %06d 命名。

    官方 frame_paths 只认 *.exr/*.png/*.jpg/*.jpeg 且按文件名排序，
    %06d 前缀保证顺序与 image_files 一致（混合扩展名也不乱序）。
    """
    os.makedirs(dest_dir, exist_ok=True)
    for i, src in enumerate(files):
        ext = os.path.splitext(src)[1].lower()
        if ext not in _FRAME_EXTS:
            ext = ".png"  # 内容靠 cv2 嗅探，扩展名只为让官方 glob 到
        dest = os.path.join(dest_dir, "%06d%s" % (i, ext))
        try:
            os.link(src, dest)
        except OSError:
            shutil.copy2(src, dest)
    return dest_dir


def _stage_hint_frames(files, dest_dir):
    """hint 帧归一成 8 位灰度 PNG 再给官方 hint reader。

    官方 SequentialHintFrameDirWindowReader 对 3 通道图取 BGR 亮度：
    粗蒙版若存成 RGBA（前景在 alpha 通道、RGB 全黑）会被读成全黑
    hint。所以这里先按 MatteBox 既有口径取通道：RGBA/LA 且 alpha
    非全不透明取 alpha，否则取亮度；16 位按 /65535 缩放。
    """
    import numpy as np
    from PIL import Image
    os.makedirs(dest_dir, exist_ok=True)
    for i, src in enumerate(files):
        with Image.open(src) as img:
            if img.mode in ("RGBA", "LA"):
                rgba = np.asarray(img.convert("RGBA"))
                if int(rgba[..., 3].min()) < 255:
                    gray = rgba[..., 3]
                else:
                    gray = np.asarray(img.convert("L"))
            elif img.mode.startswith("I;16") or img.mode == "I":
                gray = np.clip(np.asarray(img, dtype=np.float32)
                               / 65535.0 * 255.0, 0, 255).astype(np.uint8)
            else:
                gray = np.asarray(img.convert("L"))
        Image.fromarray(gray).save(
            os.path.join(dest_dir, "%06d.png" % i), compress_level=1)
    return dest_dir


def _check_frame_sizes(image_files, mask_files):
    """逐帧验尺寸（只读文件头）：官方对尺寸不一的帧会静默拉伸，
    错配要在这里中文报清，别等抠完才发现变形。"""
    try:
        from PIL import Image
    except ImportError:
        return  # Pillow 没装下面统一报依赖
    size = None
    for i, path in enumerate(image_files):
        try:
            with Image.open(path) as img:
                frame_size = img.size
        except Exception as e:
            raise RuntimeError("第 %d 帧素材读不出来：%s（%s）\n"
                               "先重跑上游节点补齐再抠。" % (i, path, e))
        if size is None:
            size = frame_size
        elif frame_size != size:
            raise RuntimeError(
                "素材帧尺寸不一：第 0 帧 %dx%d，第 %d 帧 %dx%d。"
                "CorridorKey 2.0 是整段序列一起推理，先把序列尺寸统一再跑。"
                % (size[0], size[1], i, frame_size[0], frame_size[1]))
    for i, path in enumerate(mask_files):
        try:
            with Image.open(path) as img:
                mask_size = img.size
        except Exception as e:
            raise RuntimeError("第 %d 帧粗蒙版读不出来：%s（%s）"
                               % (i, path, e))
        if mask_size != size:
            raise RuntimeError(
                "第 %d 帧尺寸对不上：素材 %dx%d，粗蒙版 %dx%d。"
                % (i, size[0], size[1], mask_size[0], mask_size[1]))
    return size


def run(payload):
    """跑 CorridorKey 2.0，返回 {"fg": [...], "alpha": [...]}。

    失败抛 RuntimeError（中文说明缺什么、怎么修），不假装成功。
    """
    cfg_in = _validate_payload(payload)
    weight_paths = _resolve_weight_paths(payload)
    _check_vendor()
    image_files = cfg_in["image_files"]
    mask_files = cfg_in["mask_files"]
    out_dir = cfg_in["out_dir"]
    total = len(image_files)
    frame_size = _check_frame_sizes(image_files, mask_files)
    try:
        import numpy  # noqa: F401 - 只验依赖
        import torch
        from PIL import Image  # noqa: F401
        import cv2  # noqa: F401
    except ImportError as e:
        raise RuntimeError(
            "CorridorKey 2.0 依赖没装好：%s\n需要 torch（CUDA 版）、"
            "torchvision、transformers、timm、numpy、opencv、"
            "safetensors、einops、scipy、pillow，装进 MatteBox 用的"
            "那个 Python 环境里再试。" % e)
    if not torch.cuda.is_available():
        raise RuntimeError(
            "CorridorKey 2.0 必须用 NVIDIA 显卡（CUDA）跑，这台机器没"
            "检测到可用 CUDA：检查显卡驱动和 torch 是否装的是 CUDA 版。")

    # vendor 路径置顶：corridorkey 包从 ck2_vendor 导入，MoGe 与
    # utils3d shim 从 third_party/MoGe 导入（官方
    # prepare_runtime_environment 也会加 MoGe 路径，这里提前加
    # 保证 import 顺序确定）。已导入的同名包若来自别处，宁可报错
    # 也不混用两套代码。
    for path in (str(_VENDOR_DIR / "third_party" / "MoGe"),
                 str(_VENDOR_DIR)):
        if path not in sys.path:
            sys.path.insert(0, path)
    loaded = sys.modules.get("corridorkey")
    if loaded is not None:
        loaded_file = getattr(loaded, "__file__", "") or ""
        if os.path.normcase(os.path.dirname(loaded_file)) != os.path.normcase(
                str(_VENDOR_DIR / "corridorkey")):
            raise RuntimeError(
                "corridorkey 包已被别处代码占用（%s），和 2.0 vendored "
                "代码冲突；重启软件再跑。" % loaded_file)
    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    os.environ.setdefault("TRANSFORMERS_OFFLINE", "1")

    try:
        from corridorkey import runtime as ck_runtime
        from corridorkey.runtime import (InferenceConfig, RuntimePaths,
                                        load_model, run_inference)
        from corridorkey.video_io import WriterConfig
    except ImportError as e:
        raise RuntimeError(
            "CorridorKey 2.0 官方代码导入失败：%s\n多半是依赖版本对不上"
            "（transformers/timm/einops/scipy/huggingface-hub），"
            "按官方 requirements 核对 MatteBox 的 Python 环境。" % e)

    os.makedirs(out_dir, exist_ok=True)
    progress_mapper = _ProgressMapper(total)
    state = {
        "progress_mapper": progress_mapper,
        "out_dir": out_dir,
        "despill_strength": cfg_in["despill_strength"],
        "auto_despeckle": cfg_in["auto_despeckle"],
        "despeckle_size": cfg_in["despeckle_size"],
        "clean_matte": (_load_despeckle()
                        if cfg_in["auto_despeckle"] else None),
        "fg": [None] * total,
        "alpha": [None] * total,
        "warnings": [],
        "despill_color": ("green" if cfg_in["despill_color"] == "auto"
                          else cfg_in["despill_color"]),
        "output_mode": cfg_in["output_mode"],
        "linearize_output": cfg_in["linearize_output"],
        "original_passthrough": cfg_in["original_passthrough"],
        "image_files": image_files,
        "need_alpha": (cfg_in["output_mode"] in ("premultiplied", "matte")
                       or cfg_in["original_passthrough"]),
        "alpha_cache": {},
    }
    if cfg_in["auto_despeckle"] and state["clean_matte"] is None:
        print("corridorkey_v2: 没找到 modules/corridorkey/"
              "corridorkey_post.py，去小岛退到 OpenCV 连通域实现。",
              file=sys.stderr, flush=True)

    def writer_factory(path, fps, size, writer_cfg, channels=3,
                       color_trc=None):
        return _PngSequenceWriter(path, fps, size, writer_cfg,
                                  channels=channels, color_trc=color_trc,
                                  state=state, total=total)

    paths = RuntimePaths(
        package_root=_VENDOR_DIR,
        weights=weight_paths["weights"],
        foundation_stats=weight_paths["foundation_stats"],
        rvm_ckpt=weight_paths["rvm_ckpt"],
        moge_checkpoint=weight_paths["moge_checkpoint"],
        cradio_dir=weight_paths["cradio_dir"],
    )
    # 时间感知/低显存自动档：运行前用 resolve_ck2_auto 解析成
    # 具体值再喂 vendor（auto_vram 关），面板 corridorKeyAuto
    # 查询走同一函数，显示值与这里实际跑的/日志打的一致。
    # 两者都 auto 时按素材尺寸+帧数+显存预算选窗（vendor
    # select_vram_profile 同表同算法）；任一手动则未手动项取
    # 16GB/4K 参考值（8 帧 + 低显存开），不落回 vendor 的
    # 80 帧大窗把显存打爆。outputs 只要 alpha+fg 两路。
    _resolved = resolve_ck2_auto(
        cfg_in["time_awareness"], cfg_in["low_gpu_memory"],
        width=frame_size[0] if frame_size else None,
        height=frame_size[1] if frame_size else None,
        frame_count=total,
        internal_resolution=cfg_in["internal_resolution"])
    if _resolved["hann_chunk"] is None:
        raise RuntimeError(
            "CorridorKey 2.0 自动档解析不了：%s。手动选时间感知"
            "帧数和低显存模式再跑。" % (_resolved["reason"] or "未知"))
    _auto_vram = False
    _chunk = _resolved["hann_chunk"]
    _low_vram = _resolved["low_vram"]
    infer_cfg = InferenceConfig(
        auto_vram=_auto_vram,
        hann_chunk=_chunk,
        hann_stride=max(1, _chunk // 2),
        low_vram=_low_vram,
        model_scale=cfg_in["internal_resolution"],
        carry_hint=cfg_in["carry_hint"],
        carry_hint_quality=cfg_in["internal_hint_strength"],
        outputs={"alpha", "fg"},
        despill_strength=cfg_in["despill_strength"],
        hint_quality=cfg_in["hint_quality"],
        frame_dir_linear=cfg_in["input_is_linear"],
        frame_dir_fps=24.0,
    )
    print("corridorkey_v2 params: time_awareness=%s low_gpu_memory=%s "
          "auto_vram=%s hann_chunk=%d hann_stride=%d low_vram=%s "
          "model_scale=%g hint_quality=%g carry_hint=%s "
          "carry_hint_quality=%g despill=%g/%s output=%s linearize=%s "
          "passthrough=%s input_linear=%s hint_frames=%d "
          "auto_resolved_chunk=%d auto_resolved_low_vram=%s "
          "vram_budget_gb=%s"
          % (cfg_in["time_awareness"], cfg_in["low_gpu_memory"],
             _auto_vram, _chunk, max(1, _chunk // 2), _low_vram,
             cfg_in["internal_resolution"], cfg_in["hint_quality"],
             cfg_in["carry_hint"], cfg_in["internal_hint_strength"],
             cfg_in["despill_strength"], state["despill_color"],
             cfg_in["output_mode"], cfg_in["linearize_output"],
             cfg_in["original_passthrough"], cfg_in["input_is_linear"],
             len(mask_files), _chunk, _low_vram,
             _resolved["budget_gb"]),
          file=sys.stderr, flush=True)

    progress_mapper.emit_initial()
    model = None
    original_writer = ck_runtime.ThreadedVideoWriter
    try:
        # Python 3.10 的 TemporaryDirectory 没有 ignore_errors 参数
        with tempfile.TemporaryDirectory(prefix="mattebox_ck2_") as tmp:
            frames_dir = _stage_frames(
                image_files, os.path.join(tmp, "input_frames"))
            infer_cfg.temp_dir = Path(tmp) / "official_tmp"
            # 官方 output_dir 只作 settings 日志落点（视频路径被
            # writer 接管），指向临时目录免得污染 out_dir。
            official_out = os.path.join(tmp, "official_out")
            initial_hint_path = None
            hint_video_path = None
            if len(mask_files) == 1 and total > 1:
                hint_dir = _stage_hint_frames(
                    mask_files, os.path.join(tmp, "hint_first"))
                initial_hint_path = os.path.join(hint_dir, "000000.png")
            elif mask_files:
                hint_video_path = _stage_hint_frames(
                    mask_files, os.path.join(tmp, "hint_frames"))
            ck_runtime.ThreadedVideoWriter = writer_factory
            try:
                # 官方 print 全走 stdout，重定向到 stderr 保协议干净。
                with contextlib.redirect_stdout(sys.stderr):
                    model = load_model(paths, device="cuda")
                    run_inference(
                        model, frames_dir, official_out, infer_cfg,
                        WriterConfig(),
                        initial_hint_path=initial_hint_path,
                        hint_video_path=hint_video_path,
                        progress=progress_mapper.stage1)
            finally:
                ck_runtime.ThreadedVideoWriter = original_writer
    except RuntimeError as e:
        message = str(e)
        if "out of memory" in message.lower():
            raise RuntimeError(
                "显存不够跑 CorridorKey 2.0：关掉占显存的软件/其他节点"
                "任务、重启 MatteBox 释放显存再试；素材分辨率越高越吃"
                "显存。原始错误：%s" % message[:500])
        # 我们自己抛的中文错误原样上抛，官方英文错误包一层中文。
        if any("\u4e00" <= ch <= "\u9fff" for ch in message):
            raise
        raise RuntimeError("CorridorKey 2.0 推理失败：%s" % message[:800])
    except Exception as e:
        raise RuntimeError("CorridorKey 2.0 推理失败：%s：%s"
                           % (type(e).__name__, str(e)[:800]))
    finally:
        if model is not None:
            del model
        try:
            torch.cuda.empty_cache()
        except Exception:
            pass

    if any(p is None for p in state["fg"] + state["alpha"]):
        raise RuntimeError(
            "CorridorKey 2.0 没写满 %d 帧 fg/alpha 就结束了，推理中途"
            "断了；看 stderr 日志定位，重启软件再试。" % total)
    progress_mapper.finish()
    result = {"fg": state["fg"], "alpha": state["alpha"]}
    if state["warnings"]:
        result["warning"] = " ".join(state["warnings"])
    return result
