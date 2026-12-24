# -*- coding: utf-8 -*-
"""桥的公共底座：路径、错误、参数校验、NDJSON 发送、模型/模块查找、帧号展开。

只放被多个模块共用的、无业务状态的小东西。
不放任务状态（那是 task_control.py）、不放日志（error_log.py）、
不放任何一个方法的业务逻辑。
CC 2026-12-10：一个文件只干一件事，1809 行堆一个文件是错的，
拆了之后任何一个桥文件都不许再超过 1000 行（测试里有回归断言）。"""
from __future__ import annotations

import glob
import json
import os
import re
import sys
import threading

# 解析联接/符号链接：本机预览把 bridge/ 联接到 code/build/sdk/，这里按
# 实体位置（主程序源码目录 code/）找 models/ 和 modules/；打包后 runtime/
# 里的 bridge 是实体目录，仍按 runtime/models、runtime/modules 找。
BRIDGE_DIR = os.path.dirname(os.path.realpath(__file__))
APP_DIR = os.path.dirname(BRIDGE_DIR)
MODELS_DIR = os.path.join(APP_DIR, "models")
MODULES_DIR = os.path.join(APP_DIR, "modules")

sys.path.insert(0, BRIDGE_DIR)

from models_catalog import MODELS, by_id, by_module, recommended_id  # noqa: E402

VERSION = "0.1.0"


def log(*args):
    print("[bridge]", *args, file=sys.stderr, flush=True)


class BridgeError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


DEFAULTS = {
    "sam": {
        "model": "sam2.1_hiera_base_plus", "threshold": 0.0,
        "fill_hole": True, "non_overlap_masks": True,
        "track_direction": "both",
    },
    "matanyone2": {
        "model": "matanyone2", "warmup": 10, "erode": 10, "dilate": 10,
        "max_size": 1080, "memory_frames": 8, "long_term_memory": True,
        "anchor_every_n_frames": 48, "temporal_smooth": True,
        "temporal_smooth_strength": 0.55, "deflicker_radius": 1,
    },
    "corridorkey": {
        "model": "corridorkey_green", "despill_strength": 0.5,
        "auto_despeckle": False, "despeckle_size": 400,  # 2026-12-23 新节点默认关（细结构会被误吃）；旧工程已存值不改
        "image_size": 2048, "input_is_linear": False,
        # 2026-12-23 参数补全：默认值=补全前实际行为，旧工程
        # 缺这些键时语义不变。
        "time_awareness": "auto", "low_gpu_memory": "auto",
        "internal_resolution": "1", "use_alpha_hint": True,
        "hint_frames": "all", "hint_reference_frame": 0,
        "hint_quality": 0.95, "internal_hint_strength": 0.95,
        "carry_hint": True, "despill_color": "auto",
        "output_mode": "straight", "linearize_output": False,
        "original_passthrough": False,
    },
    "vitmatte": {
        "model": "vitmatte_base_hf", "threshold": 0.5,
        "core_erode": 10, "outer_dilate": 10,
        "despill": False, "despill_strength": 50,
        "feather": 0, "blur_radius": 0, "shrink_expand": 0,
    },
    "export": {
        "format": "png_sequence", "exr_bit_depth": "16f",
        "exr_compression": "ZIP", "dwa_quality": 45, "fps": 25,
    },
}

# 预设：专业用户一键套参数，套完所有参数还能再单项改，不藏起来。
PRESETS = [
    {"id": "1080p_fast", "name": "1080p 快速",
     "remark": "先看效果：max-size 720，warmup 5",
     "params": {"matanyone2": {"max_size": 720, "warmup": 5},
                "export": {"format": "png_sequence"}}},
    {"id": "1080p_quality", "name": "1080p 画质",
     "remark": "默认推荐：max-size 1080，warmup 10，时间平滑 0.55",
     "params": {"matanyone2": {"max_size": 1080, "warmup": 10},
                "export": {"format": "png_sequence"}}},
    {"id": "4k_proxy", "name": "4K 代理",
     "remark": "4K 先降到 1280 出 alpha 再套回原片，显存稳",
     "params": {"matanyone2": {"max_size": 1280, "warmup": 10},
                "export": {"format": "exr_sequence", "exr_compression": "ZIP"}}},
    {"id": "archive", "name": "存档",
     "remark": "EXR 16f + PIZ（有颗粒）或 ZIP，长期存档用",
     "params": {"export": {"format": "exr_sequence", "exr_bit_depth": "16f",
                           "exr_compression": "PIZ"}}},
]


def module_dir(module):
    return os.path.join(MODULES_DIR, module)


_module_installed_cache = {}


def module_installed(module):
    """模块装没装：runner.py 在、非空、且能解析（空文件/坏语法
    以前也报已装，进 runner 才炸）。
    结果按 (路径,大小,mtime) 缓存：getModelStatus 对 19 个模型
    各问一次，以前每次都重读+compile runner.py，单次状态查询
    中位数 56ms；文件变了缓存自动失效。"""
    path = os.path.join(module_dir(module), "runner.py")
    try:
        st = os.stat(path)
        key = (path, st.st_size, st.st_mtime_ns)
    except OSError:
        return False
    cached = _module_installed_cache.get(key)
    if cached is not None:
        return cached
    try:
        if st.st_size == 0:
            result = False
        else:
            with open(path, "r", encoding="utf-8") as handle:
                compile(handle.read(), path, "exec")
            result = True
    except (OSError, SyntaxError, UnicodeDecodeError, ValueError):
        result = False
    for old in [k for k in _module_installed_cache if k[0] == path]:
        del _module_installed_cache[old]
    _module_installed_cache[key] = result
    return result


def model_path(model):
    # 2026-12-18 一个模型一个文件夹并列：catalog 的 rel_path 指向
    # models/<模型文件夹>/...；没有 rel_path 的旧条目仍按 module/file。
    rel = model.get("rel_path")
    if rel:
        return os.path.join(MODELS_DIR, *rel.split("/"))
    return os.path.join(MODELS_DIR, model["module"], model["file"])


def require_module(module):
    if not module_installed(module):
        raise BridgeError(
            "MODULE_NOT_INSTALLED",
            "模块 %s 没装：modules/%s/ 文件夹里没有 runner.py。\n"
            "去模型管理里看缺什么，或从安装包里把 modules/%s/ 拷回来。" % (module, module, module))


def require_model(model_id):
    model = by_id(model_id)
    if model is None:
        raise BridgeError("MODEL_UNKNOWN", "不认识这个模型：%s" % model_id)
    if not model_supported(model):
        # B19：MEMatte / BiRefNet 这些在 Phase 1
        # 的 runner 里跑不了——别等进了 runner 才报“不认识这个权重文件”，
        # 在这里就讲清楚，界面下拉里也不列它们。
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "模型 %s 还跑不了：%s\n"
            "请换同模块里推荐的模型（下拉里只列能跑的）。"
            % (model["name"], model["remark"]))
    path = model_path(model)
    if model.get("dir"):
        if not os.path.isdir(path):
            raise BridgeError(
                "MODEL_NOT_INSTALLED",
                "模型 %s 没下载：%s 目录不存在。\n"
                "这个模型是目录型权重：把整个目录（%s）拷到这个位置再试。" % (
                    model["name"], path, model["remark"]))
    elif not os.path.isfile(path):
        raise BridgeError(
            "MODEL_NOT_INSTALLED",
            "模型 %s 没下载：%s 不存在。\n"
            "打开模型管理，下载 %s（%s）再试；也可以只拷这个文件过来。" % (
                model["name"], path, model["name"], model["remark"]))
    # 文件在不等于文件对：复用 download_manager.check_installed
    # 的大小/SHA/文件头口径（截断/稀疏假文件/随机字节/文本权重
    # 在这里中文拒绝，不进 runner 炸 torch 英文错）。
    from download_manager import check_installed
    _ok, _why = check_installed(model, path)
    if not _ok:
        raise BridgeError(
            "MODEL_CORRUPT",
            "模型 %s 的文件不对：%s\n%s\n%s 再试。"
            % (model["name"], _why, path,
               ("按说明补全这个目录里的文件后" if model.get("dir")
                else "删掉它，在模型管理里重新下载 %s（%s）" % (
                    model["name"], model["remark"]))))
    return model, path


def _short(value):
    """报错里引用用户给的值：截断，别把一万位数字/超长字符串整段
    塞进错误消息（界面弹框会被撑爆，日志也刷屏）。"""
    text = repr(value)
    return text if len(text) <= 60 else text[:57] + "…"


def _as_int(params, key, default, minimum, maximum, label):
    """取整型参数：不是数字、超出范围都报清楚错，不让它在后面炸成
    INTERNAL_ERROR 或静默变成别的值。
    第 27 轮（A-L3/D-7）：bool 和非整数浮点不再静默截断——True 会被
    int() 变成 1、25.9 会被截成 25，都是悄悄改用户参数，必须报错。"""
    raw = params.get(key, default)
    if isinstance(raw, bool) or isinstance(raw, str):
        # 数字字符串（"25"）也不认：参数类型错了要当场报，
        # 不能靠 int() 静默吞掉（工程/界面传错类型时最难查）。
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是整数：收到的是 %s，请改成 %d 到 %d 之间的整数。"
                          % (label, _short(raw), minimum, maximum))
    if isinstance(raw, float) and not (raw == raw and abs(raw) != float("inf")):
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是有限数字：%s，请改成 %d 到 %d 之间的整数。"
                          % (label, _short(raw), minimum, maximum))
    if isinstance(raw, float) and not raw.is_integer():
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 必须是整数，收到的是小数 %s，请改成 %d 到 %d 之间的整数。"
                          % (label, _short(raw), minimum, maximum))
    try:
        value = int(raw)
    except (TypeError, ValueError, OverflowError):
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是数字：%s，请改成 %d 到 %d 之间的整数。"
                          % (label, _short(raw), minimum, maximum))
    if value < minimum or value > maximum:
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 超出范围：%s，只能在 %d 到 %d 之间。"
                          % (label, _short(value), minimum, maximum))
    return value


def _as_float(params, key, default, minimum, maximum, label):
    raw = params.get(key, default)
    if isinstance(raw, bool) or isinstance(raw, str):
        # 与 _as_int 一致：数字字符串（"0.5"）也不认，类型错当场报。
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是数字：收到的是 %s，请改成 %s 到 %s 之间的数字。"
                          % (label, _short(raw), minimum, maximum))
    try:
        value = float(raw)
    except (TypeError, ValueError, OverflowError):
        # OverflowError：10**400 这种极大整数 float() 会溢出，
        # 以前冒泡成英文 INTERNAL_ERROR，现在报中文人话。
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是数字（或大得离谱）：%s，请改成 %s 到 %s 之间的数字。"
                          % (label, _short(raw), minimum, maximum))
    if value != value or abs(value) == float("inf"):
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 不是有限数字：%s，请改成 %s 到 %s 之间的数字。"
                          % (label, _short(raw), minimum, maximum))
    if value < minimum or value > maximum:
        raise BridgeError("PARAM_INVALID",
                          "参数 %s 超出范围：%s，只能在 %s 到 %s 之间。"
                          % (label, _short(value), minimum, maximum))
    return value



def _as_bool(params, key, default, label):
    """取布尔参数：只认 true/false、0/1、"true"/"false"/"1"/"0"/
    "yes"/"no"。以前 "banana" 这类字符串被当成 False 静默吞掉——
    用户勾了前景却导不出，还不知道为什么。认不出来就报 PARAM_INVALID。"""
    raw = params.get(key, default)
    if isinstance(raw, bool):
        return raw
    if isinstance(raw, int) and raw in (0, 1):
        return bool(raw)
    if isinstance(raw, str) and raw.strip().lower() in (
            "1", "true", "yes", "0", "false", "no"):
        return raw.strip().lower() in ("1", "true", "yes")
    raise BridgeError("PARAM_INVALID",
                      "参数 %s 必须是开/关（true/false），收到的是：%s。"
                      % (label, _short(raw)))


def _check_str(value, label, code="PARAM_INVALID"):
    """路径/名字类参数必须是字符串：列表/数字传进来时 os.path.*
    会抛英文 TypeError 冒泡成 INTERNAL_ERROR，先在这里讲清楚。"""
    if not isinstance(value, str):
        raise BridgeError(code, "%s 必须是文字路径，收到的是：%s。"
                          % (label, _short(value)))
    return value


_emit_lock = threading.Lock()


def _sanitize_json(obj):
    """NaN/Infinity 不是合法 JSON：json.dumps 默认会写出 NaN 字面量，
    C++ 侧解析整行失败、回包丢失。非有限浮点一律换成 None。"""
    if isinstance(obj, float):
        return obj if (obj == obj and abs(obj) != float("inf")) else None
    if isinstance(obj, dict):
        return {k: _sanitize_json(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [_sanitize_json(v) for v in obj]
    return obj


def _emit(obj):
    # 多线程都会调（下载回调 + runner 进度转发）：加锁，别让两行 JSON
    # 交错写坏一行，界面解析不到就丢事件。
    with _emit_lock:
        sys.stdout.write(json.dumps(_sanitize_json(obj), ensure_ascii=False,
                                    allow_nan=False) + "\n")
        sys.stdout.flush()


# 进程工具（_pid_alive / _remove_quiet）已搬到 process_tools.py，
# 这里不再定义；需要的地方直接从那里 import。


_RUNNABLE_FILES = {
    # ViTMatte 小/大版 .pth、MEMatte ViT-S 的 mam2_matter.pth 都能跑。
    "vitmatte": {"vitmatte_s_dis.pth", "vitmatte_b_dis.pth", "mam2_matter.pth",
                 },
    "corridorkey": {"corridorkey_v1.0.safetensors",
                    "corridorkeyblue_1.0.safetensors",
                    "corridorkey_v2.safetensors"},
}
# 目录型权重（HF transformers 目录）能跑的家族：ViTMatte-B 目录、BiRefNet 系。
_RUNNABLE_MODEL_DIRS = {"vitmatte": {"vitmatte", "birefnet", "pixelmatte"},
                        "automatting": {"birefnet"},
                        "inpaint": {"powerpaint"}}


def model_supported(model):
    """这个模型现在能不能跑（不只是能不能下）。"""
    if model["module"] == "vitmatte":
        if model.get("dir"):
            return model.get("family") in _RUNNABLE_MODEL_DIRS["vitmatte"]
        return model["file"].lower() in _RUNNABLE_FILES["vitmatte"]
    if model["module"] == "corridorkey":
        # 只认绿/蓝两份官方 safetensors；同模块塞别的权重不假装能跑。
        return model["file"].lower() in _RUNNABLE_FILES["corridorkey"]
    if model["module"] == "sam2":
        return model.get('family') in ('sam2.1', 'efficienttam', 'sam3')
    if model["module"] == "rvm":
        # 旧 rvm 模块条目（torchscript 名）不跑；RVM 在自动抠像节点
        # 用 auto_rvm（RVM/rvm_mobilenetv3.pth）。
        return False
    if model["id"] in ("videomama", "inspyrenet"):
        return False
    if model["module"] in ("automatting", "inpaint") and model.get("dir"):
        return model.get("family") in _RUNNABLE_MODEL_DIRS.get(model["module"], set())
    return True


def require_model_for_node(model_id, module, hint):
    """模型 id 必须属于本节点模块；塞进别的模块的权重先中文拦下，
    不拿别的权重喂 runner 才炸英文错。未知 id 交给 require_model 报。"""
    model = by_id(model_id)
    if model is not None and model["module"] != module:
        raise BridgeError(
            "MODEL_UNSUPPORTED",
            "模型 %s 不是这个节点的模型（它属于 %s 模块）。%s"
            % (model["name"], model["module"], hint))


def _expand_pattern(pattern):
    """把 fg_%04d.png 这种通配符展开成排好序的文件列表。
    只认纯数字帧号的文件：R20——帧文件夹里混进一个
    frame_0005_backup.png，`frame_*.png` 也会把它匹配进来，
    多算一帧，导出报帧数对不上。%04d 还原成“纯数字”的正则再过一遍，
    位数不限（MatAnyone2 输出也可能是 5 位数）。"""
    import glob
    import re
    if "%" in pattern:
        # R14-4：目录部分先 escape——视频名里有 [ ] * ? 时，
        # glob 会把它们当通配符，文件明明在却一个都找不回来。
        # 只 escape 目录，文件名里的 %04d 还是要换成 *。
        d, f = os.path.split(pattern)
        # 只有最后一个 %04d 是帧号占位；前缀里自带的 %/[ ] 是
        # 字面字符，要 escape，不然 clip%04d 前缀会误删
        # clip1234_fg_0007、clip[ab] 前缀的旧帧又清不掉。
        head, sep, tail = f.rpartition("%")
        if sep and re.fullmatch(r"\d*d.*", tail, re.S):
            m = re.match(r"(\d*d)(.*)", tail, re.S)
            glob_name = glob.escape(head) + "*" + glob.escape(m.group(2))
            name_re = re.compile(
                "^" + re.escape(head) + r"(\d+)"
                + re.escape(m.group(2)) + "$")
        else:
            glob_name = glob.escape(f)
            name_re = re.compile("^" + re.escape(f) + "$")
        files = glob.glob(os.path.join(glob.escape(d), glob_name))
        files = [p for p in files
                 if name_re.match(os.path.basename(p))]
        # 第三轮：不能按文件名字典序排——帧数过 9999 后文件名变 5 位，
        # frame_10000.png 字典序排在 frame_9999.png 前面，导出按列表
        # 顺序重命名会把帧序打乱、入点切片也切错帧。按帧号数值排
        # （捕获组就是 %04d 那段，前缀里自带的数字不算帧号）。
        def _frame_key(p):
            m = name_re.match(os.path.basename(p))
            return (int(m.group(1)) if m and m.groups() else 0, p)
        files.sort(key=_frame_key)
    else:
        files = [pattern] if os.path.isfile(pattern) else []
    return files



def _frame_number_of(path, pattern=None):
    """从帧文件名里取帧号：给了 pattern 就按 %04d 捕获组取，
    没给就取扩展名前最后一串数字。取不到回 None。"""
    name = os.path.basename(path)
    if pattern and "%" in os.path.basename(pattern):
        f = os.path.basename(pattern)
        name_re = re.compile(
            "^" + re.sub(r"%\d*d", lambda m: r"(\d+)", re.escape(f)) + "$")
        match = name_re.match(name)
        return int(match.group(1)) if match else None
    stem = os.path.splitext(name)[0]
    match = re.search(r"(\d+)$", stem)
    return int(match.group(1)) if match else None


def _check_sequence_contiguous(files, label, pattern=None):
    """查一串帧的帧号连续性，返回帧号列表（取不到帧号回 None 不拦）。

    中间缺号绝不能静默重编号：缺 0002 时后面的帧会整体错位一帧，
    和另一路/时间线就对不上了，还假装成功。缺哪帧就指明哪帧。"""
    numbers = [_frame_number_of(f, pattern) for f in files]
    if any(n is None for n in numbers):
        return None
    seen = set()
    for n in numbers:
        if n in seen:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "%s有重复帧号：第 %04d 帧出现两次，没法确定帧序。"
                "检查输入序列，把重复文件移走再跑。" % (label, n))
        seen.add(n)
    if numbers:
        # 只收集前 10 个缺号、总数用跨度算：帧号从 0 跳到一亿时
        # 以前把整个缺口展开成列表，桥卡死/爆内存（导出侧同坑）。
        ordered = sorted(seen)
        missing_total = (ordered[-1] - ordered[0] + 1) - len(ordered)
        missing = []
        for prev, cur in zip(ordered, ordered[1:]):
            for n in range(prev + 1, min(cur, prev + 11)):
                missing.append(n)
                if len(missing) >= 10:
                    break
            if len(missing) >= 10:
                break
        if missing_total > 0:
            raise BridgeError(
                "MISSING_FRAMES",
                "%s缺帧：缺第 %s 帧（共缺 %d 帧），不能跳过缺号直接"
                "重编号，后面的帧会整体错位。\n补齐缺帧，或重新跑"
                "上游节点把这一段补出来。"
                % (label, "、".join("%04d" % n for n in missing[:10]),
                   missing_total))
    return numbers


def sequence_window(params, total, label="时间线范围"):
    """时间线入/出点 → 输入文件列表的下标区间 [start, end]（end 含）。

    界面把入/出点换算成“相对这个节点输入的帧号”发下来
    （start_frame/end_frame）；没发就按整段。越界、空区间中文报错，
    不静默钳到整段——不然用户以为截了段，实际跑了整条片子。
    """
    start = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    end = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if total <= 0:
        raise BridgeError("PARAM_INVALID",
                          "%s没有帧：先跑上游节点再试。" % label)
    if start >= total:
        raise BridgeError(
            "PARAM_INVALID",
            "%s起始帧 %d 超出范围：输入只有 %d 帧（0 到 %d）。"
            % (label, start, total, total - 1))
    if end < 0:
        end = total - 1
    if end >= total:
        raise BridgeError(
            "PARAM_INVALID",
            "%s结束帧 %d 超出范围：输入只有 %d 帧（0 到 %d）。"
            % (label, end, total, total - 1))
    if end < start:
        raise BridgeError(
            "PARAM_INVALID",
            "%s没有交集：起始帧 %d、结束帧 %d。把入点/出点调到"
            "素材范围内再跑。" % (label, start, end))
    return start, end


def input_origin(params, port="image"):
    """某一路输入第 0 个文件对应的时间线全局帧号。

    界面按输入口发 input_origins（{port: origin}）；老调用没有就退回
    input_origin（主输入起点），再没有就是 0。
    """
    origins = params.get("input_origins")
    if isinstance(origins, dict) and port in origins:
        try:
            return int(origins[port])
        except (TypeError, ValueError):
            pass
    try:
        return int(params.get("input_origin") or 0)
    except (TypeError, ValueError):
        return 0


def route_window(params, files, port, label="输入序列"):
    """时间线入/出点 → 这一路输入文件列表的下标区间 [start, end]（end 含）。

    界面发 timeline_in/timeline_out（全局帧号）+ input_origins（每路
    第 0 个文件的全局帧号）；本函数按这一路自己的起点换算，多路输入的
    帧号口径不同也不会切错。没发全局范围时退回 start_frame/end_frame
    （相对主输入），再没有就按整段。
    """
    total = len(files)
    if total <= 0:
        raise BridgeError("PARAM_INVALID",
                          "%s没有帧：先跑上游节点再试。" % label)
    if params.get("timeline_in") is None \
            and params.get("timeline_out") is None:
        return sequence_window(params, total, label)
    start = _as_int(params, "timeline_in", 0, 0, 10 ** 9, "入点帧")
    end = _as_int(params, "timeline_out", -1, -1, 10 ** 9, "出点帧")
    origin = input_origin(params, port)
    first = max(0, start - origin)
    # 没定出点 = 到这一路的最后一帧，入点仍然生效。
    last = total - 1 if end < 0 else min(total - 1, end - origin)
    if first > last:
        raise BridgeError(
            "PARAM_INVALID",
            "时间线入点/出点（第 %d–%d 帧）和「%s」的帧范围"
            "（第 %d–%d 帧）没有交集，请调整入点/出点再跑。"
            % (start, end, label, origin, origin + total - 1))
    return first, last


def _check_frame_numbers_match(pairs):
    """多路序列逐帧配对前查帧号一致：pairs=[(label, files, pattern)]。
    只查帧数相等不够——背景 0000-0002、前景 0001-0003 帧数一样
    却整体错位一帧，合成出来是错的还不报错。"""
    checked = []
    for label, files, pattern in pairs:
        numbers = _check_sequence_contiguous(files, label, pattern)
        if numbers:
            checked.append((label, numbers))
    for (label_a, nums_a), (label_b, nums_b) in zip(checked, checked[1:]):
        if nums_a != nums_b:
            raise BridgeError(
                "SEQUENCE_FRAME_MISMATCH",
                "%s和%s帧号对不上：%s是第 %04d–%04d 帧，%s是第 "
                "%04d–%04d 帧，逐帧配对会错位。\n检查两个口接的是"
                "不是同一段素材（Trim/Global 范围对齐）。"
                % (label_a, label_b, label_a, nums_a[0], nums_a[-1],
                   label_b, nums_b[0], nums_b[-1]))


# node_params 已知键（桥各方法真读的键 + 调色动态键前缀）。
# 打错参数名以前静默忽略，用户以为调了其实没生效；现在未知键
# 记进 _unknown_node_param_keys，调用方回 warning 明说。
KNOWN_NODE_PARAM_KEYS = {
    "add_curve", "alpha_pattern", "auto_despeckle",
    "background_pattern", "blur_radius", "box", "color_type",
    "center_x", "center_y", "corner_radius", "crop", "fill",
    "fill_method", "filter", "frame_count", "garbage_invert",
    "garbage_pattern", "height", "height_px", "invert", "level",
    "method", "num_passes", "paint_mode", "sample_colors", "soft_edge",
    "solid", "time_mode", "width", "width_px",
    "config", "config_path", "conversion", "core_erode",
    "custom_primaries", "depth", "despill", "despill_strength",
    "dilate", "dwa_quality", "effect_mask_pattern", "end_frame",
    "erode", "export_alpha", "export_fg", "exr_bit_depth",
    "exr_compression", "feather", "fg_pattern", "fill_hole",
    "foreground_pattern", "format", "fps", "frame_dir",
    "frame_idx", "frames", "gain", "global_in", "global_out",
    "histogram_mode", "hold_first", "hold_last", "image",
    "image_pattern", "image_size", "in_frame", "input_dir",
    "input_files", "input_is_linear", "input_name", "input_origin",
    "input_color_space",
    "input_color_space",
    "input_origins", "input_pattern", "invert_alpha", "invert_effect_mask",
    "labels", "level_black", "level_gamma", "level_out_high",
    "level_out_low", "level_white", "look", "loop", "make_alpha_solid",
    "mask", "mask_pattern", "max_size", "memory_frames",
    "missing_frames", "model", "model_id", "node_id",
    "non_overlap_masks", "obj_id", "offset_x", "offset_y",
    "operator", "out", "out_dir", "out_frame", "outer_dilate",
    "outer_dilate_manual",
    "output_curve", "output_space", "path", "pixel_aspect",
    "points", "post_multiply", "pre_divide", "prefix",
    "preview_mp4", "proxy", "range_highlight_start",
    "range_shadow_end", "reference_pattern", "refined_dir",
    "remove_curve", "reverse", "sequence_files", "shrink_expand",
    "source_curve", "source_gamma", "source_space", "start_frame",
    "temporal_smooth", "temporal_smooth_strength", "threshold",
    "timeline_in", "timeline_out",
    "track_direction", "trim_in", "trim_out", "video",
    "video_height", "video_width", "warmup", "white_adaptation",
    "window", "long_term_memory", "anchor_every_n_frames",
    "deflicker_radius", "sequence_files",
}
KNOWN_NODE_PARAM_KEYS |= {
    "%s_%s" % (range_name, key)
    for range_name in ("master", "shadows", "midtones", "highlights")
    for key in ("tint_r", "tint_g", "tint_b", "hue", "saturation",
                "contrast", "gain", "lift", "gamma", "brightness")}
KNOWN_NODE_PARAM_KEYS |= {
    "amount_solid", "amount_solid_x", "amount_solid_y",
    "amount_soft", "amount_soft_x", "amount_soft_y",
    "amount_both", "amount_both_x", "amount_both_y",
    "blend", "channel_r", "channel_g", "channel_b", "channel_a",
    "filter", "lock_xy", "strength_pattern"}
KNOWN_NODE_PARAM_KEYS |= {
    "suppress_%s" % color for color in
    ("red", "yellow", "green", "cyan", "blue", "magenta")}
KNOWN_NODE_PARAM_KEYS |= {
    # 样本学习（CopyCat 式）节点参数。
    "sample_frames", "epochs", "crop_size", "model_size",
    "batch_size_type", "batch_size", "checkpoint_interval",
    "contact_sheet_interval", "multi_resolution", "use_gpu",
    "data_dir", "initial_weights", "checkpoint_file",
    "resume_training", "node_name", "ground_truth_pattern",
    "preview_pattern", "model_file", "optimize_speed_memory",
    "image_present_frames", "ground_truth_present_frames",
    "preview_present_frames",
    "loss_smoothness", "loss_log_scale", "loss_show_original",
    "keep_checkpoints"}
KNOWN_NODE_PARAM_KEYS |= {
    # 清洁板（Clean Plate）与 DK（Delta Keyer）参数（2026-12-20）。
    "bg_r", "bg_g", "bg_b", "lock_picking", "threshold_low",
    "threshold_high", "range_width", "grow_edges", "crop_left",
    "crop_bottom", "crop_right", "crop_top", "hold_frame",
    "view_mode", "clean_plate_pattern", "solid_pattern",
    "solid_invert", "balance", "pre_blur", "pre_matte_enable",
    "pre_threshold_low", "pre_threshold_high", "pre_soft_range",
    "pre_erode", "matte_threshold_low", "matte_threshold_high",
    "clean_background", "clean_foreground", "restore_fringe",
    "erode_dilate", "matte_blur", "spill_amount", "spill_balance",
    "replace_mode",
    # 第二轮（2026-12-20）：Ranges 累积、Pre-Matte Blur、
    # Replace Color、Solid 优先级/补色。
    "range_sampled", "range_min_r", "range_min_g", "range_min_b",
    "range_max_r", "range_max_g", "range_max_b", "pre_matte_blur",
    "replace_r", "replace_g", "replace_b", "solid_priority",
    "solid_replace_enable", "solid_replace_r", "solid_replace_g",
    "solid_replace_b", "hold_source"}


KNOWN_NODE_PARAM_KEYS |= {
    # CorridorKey 参数补全（2026-12-23）。
    "time_awareness", "low_gpu_memory", "internal_resolution",
    "use_alpha_hint", "hint_frames", "hint_reference_frame",
    "hint_quality", "internal_hint_strength", "carry_hint",
    "despill_color", "output_mode", "linearize_output",
    "original_passthrough"}


def unknown_node_params_warning(merged):
    unknown = merged.get("_unknown_node_param_keys") or []
    if not unknown:
        return ""
    return ("注意：参数 %s 不认识（可能是名字打错了），这次没有"
            "生效；检查参数名再跑。" % "、".join(unknown))


def _merged_node_params(params):
    """节点参数平铺或放 node_params 里（工程文件透传），统一合并。
    node_params 不是对象（比如传了字符串）必须报错——以前静默忽略，
    用户调的参数全没生效还以为跑的是新参数。"""
    merged = {}
    nested = params.get("node_params")
    if nested is not None:
        if not isinstance(nested, dict):
            raise BridgeError(
                "PARAM_INVALID",
                "node_params 必须是参数对象，收到的是：%s。"
                "检查工程文件/调用方传参。" % _short(nested))
        merged.update(nested)
        unknown = sorted(
            k for k in nested
            if k not in KNOWN_NODE_PARAM_KEYS)
        if unknown:
            merged["_unknown_node_param_keys"] = unknown
    for key, value in params.items():
        if key != "node_params":
            merged[key] = value
    return merged
