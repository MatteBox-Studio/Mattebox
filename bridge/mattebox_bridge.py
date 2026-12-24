# -*- coding: utf-8 -*-
"""MatteBox Python 桥：C++ 界面 ↔ Python 业务，QProcess + NDJSON（瘦入口）。

这个文件只做三件事，别再往里堆业务：
  1. NDJSON 协议：读一行 JSON 请求，分发，写一行 JSON 回包/事件；
  2. 简单方法：ping / listModules / getModelStatus / getDefaults /
     listExrCompressions / 下载管理（DownloadManager 单例）；
  3. 长任务调度：长任务放工作线程跑，主循环继续读 stdin，stopTask
     才能插队进来（任务状态本身在 task_control.py）。
业务逻辑按职责分在：
  common.py（公共底座）/ task_control.py（任务+停止+runner）/
  error_log.py（按窗口的错误日志）/ video_io.py（导入/解帧/跟踪/
  抠像/精修）/ export_validation.py（导出参数+编排）/
  models_catalog.py / download_manager.py / trimap.py / exporters.py。
CC 2026-12-10：一个文件只干一件事。1809 行堆一个文件是错的，
拆完任何一个桥文件都不许超过 1000 行（测试里有回归断言）。
协议跟 Win_box 的 bridge.md 一样：请求 {"id":12,"method":"...",
  "params":{}}，回包 {"id":12,"ok":true,"result":{...}} 或
  {"id":12,"ok":false,"error":{"code":"...","message":"..."}}，
  事件无 id。日志只走 stderr，stdout 每行恰好一个完整 JSON。"""
from __future__ import annotations

import errno
import json
import os as _os

# OpenCV 的 OpenEXR 编解码默认禁用，且设置必须在首次 import cv2
# 之前生效。matte_nodes 等模块在桥启动时就 import cv2，所以
# 这里在任何业务模块导入前先打开，否则 EXR 素材读不出来。
_os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")
import os as _os

# OpenCV 的 OpenEXR 编解码默认禁用，且设置必须在首次 import cv2
# 之前生效。matte_nodes 等模块在桥启动时就 import cv2，所以
# 这里在任何业务模块导入前先打开，否则 EXR 素材读不出来。
_os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")
import queue
import os
import sys
import time

# stdio 钉 UTF-8：Windows 默认 cp936 时中文 NDJSON 请求会崩桥/
# 乱码（桥协议是 UTF-8）。入口处 reconfigure，不靠环境变量。
for _stream in (sys.stdin, sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
import threading

from common import (
    APP_DIR, DEFAULTS, MODELS_DIR, PRESETS, VERSION, BridgeError, _emit,
    by_id, by_module, log, model_path, model_supported, module_dir,
    module_installed, recommended_id,
)
from error_log import LOG_DIR, _log_error, do_get_error_log  # noqa: F401 (LOG_DIR 供老测试/兼容保留)
from apply_refined import do_apply_refined
from export_validation import do_export
from task_control import (
    LONG_METHODS, current_task, do_pause_task, do_resume_task,
    do_stop_task, finish_task, try_start_task,
)
from matte_tasks import (
    _synth_matte_input_video,  # noqa: F401 (老测试直接调它)
    do_corridorkey_matte, do_matanyone2_matte, do_sam2_preview,
    do_sam2_track, do_vitmatte_refine,
)
from video_io import do_import_video as _do_import_video_raw
from color_nodes import (
    do_color_corrector, do_color_space, do_gamut, do_ocio_color_space,
)
from loader_nodes import (  # noqa: E402
    apply_loader, do_loader_node, has_loader_params, parse_loader_params)
from erode_dilate_node import do_erode_dilate
from copycat_nodes import (
    do_copycat_inference, do_copycat_info, do_copycat_train)
from merge_nodes import do_merge
from matte_nodes import (
    do_clean_plate, do_ellipse_mask, do_polygon_mask, do_rectangle_mask,
)
from delta_keyer import do_delta_keyer
from node_outputs import normalize_result
from roto_nodes import (
    do_roto_brush, do_roto_freeze, do_roto_preview,
    do_roto_apply_post, do_roto_refine_preview, do_roto_unfreeze,
)
from project_io import do_load_project, do_save_project
from model_nodes import do_model_node
from corridorkey_auto import do_corridor_key_auto
import exporters
from exporters import list_exr_compressions  # noqa: E402
from download_manager import DownloadManager, installed_bytes
from models_catalog import MODELS, download_urls

# 兼容：老测试直接 import mattebox_bridge 取这些名字（_expand_pattern /
# do_apply_refined / do_get_error_log），它们现在住在别的模块里，
# 这里重新导出，NDJSON 的方法名和回包形状一律不变，C++ 不用改。
from common import _expand_pattern  # noqa: F401,E402
from common import _as_int, _as_float  # noqa: F401,E402


def do_import_video(params):
    """importVideo：老行为不变；带了非默认 Loader 参数（Trim/Hold/
    Loop/Reverse/Global/Alpha/Remove Curve 等）时，解帧后对帧文件夹
    应用同一套映射（loader_nodes.apply_loader），结果真生效。
    注意：start_frame/end_frame 已在解帧时截过，这里不再重复截——
    传给 apply_loader 前把它们摘掉，trim_* 才是映射层的截取。"""
    # Loader 参数先校验再解帧：以前坏参数（source_gamma 写错等）
    # 解完帧才报错，白等一轮、旧帧还可能已被换掉。
    parse_loader_params(params)
    info = _do_import_video_raw(params)
    if not has_loader_params(params):
        return info
    import os as _os
    from loader_nodes import _expand_with_gaps
    source = _expand_with_gaps(
        _os.path.join(info["frame_dir"], "frame_%04d.png"))
    loader_params = {k: v for k, v in params.items()
                     if k not in ("start_frame", "end_frame")}
    # 原地应用：先写到旁边临时目录再换回来，避免边读边写同一批文件。
    import tempfile as _tempfile
    # 唯一暂存名：以前固定 .loader-<pid>，预存同名目录里的文件
    # 会被搬进帧目录、目录被递归删（第2轮实测）。
    staging = _tempfile.mkdtemp(
        prefix=_os.path.basename(info["frame_dir"]) + ".loader-",
        dir=_os.path.dirname(info["frame_dir"]) or ".")
    import shutil as _shutil
    try:
        applied = apply_loader(loader_params, source, staging,
                               params.get("node_id", ""))
        for name in _os.listdir(info["frame_dir"]):
            if name.startswith("frame_") and name.endswith(".png"):
                _os.remove(_os.path.join(info["frame_dir"], name))
        for name in _os.listdir(staging):
            _shutil.move(_os.path.join(staging, name),
                         _os.path.join(info["frame_dir"], name))
    finally:
        # 失败/被停也要清暂存区，别在素材旁边留 .loader-<pid> 垃圾。
        _shutil.rmtree(staging, ignore_errors=True)
    info["frame_count"] = applied["frame_count"]
    info["frames"] = applied["frame_count"]
    # Loader 可能改了尺寸（pixel_aspect 横向缩放）：width/height
    # 跟实际写出的帧走，别还报导入时的旧尺寸。
    if applied.get("width"):
        info["width"] = applied["width"]
    if applied.get("height"):
        info["height"] = applied["height"]
    info["first_frame"] = _os.path.join(info["frame_dir"], "frame_0000.png")
    if applied.get("warning"):
        info["warning"] = (info.get("warning", "") + " "
                           + applied["warning"]).strip()
    info["loader"] = applied["loader"]
    return info


def do_ping(params):
    return {"version": VERSION, "app_dir": APP_DIR, "ok": True}


def do_list_modules(params):
    out = []
    for module in ("sam2", "matanyone2", "corridorkey", "vitmatte", "rvm"):
        out.append({
            "module": module,
            "installed": module_installed(module),
            "runner": os.path.join(module_dir(module), "runner.py"),
            "models": [m["id"] for m in by_module(module)],
        })
    return {"modules": out}



def do_get_model_status(params):
    out = []
    for model in MODELS:
        path = model_path(model)
        # 已装判定复用 check_installed 大小/SHA/文件头口径：
        # 只看文件存在时，截断/稀疏假文件也报已装。
        installed, _installed_why = _manager().check_installed(model)
        out.append({
            "id": model["id"], "module": model["module"], "name": model["name"],
            "family": model.get("family", model["module"]),
            "nodes": model.get("nodes") or [],
            "file": model["file"], "size_mb": model.get("size_mb"),
            "remark": model["remark"], "license": model["license"],
            "url": model.get("url"), "mirror_url": model.get("mirror_url"),
            "extra_mirror_urls": model.get("extra_mirror_urls") or [],
            "download_urls": download_urls(model),
            "manual_url": model.get("manual_url"),
            "manual_mirror_url": model.get("manual_mirror_url"),
            "source_note": model.get("source_note") or "",
            "gated": model.get("gated", False),
            "dir": bool(model.get("dir")),
            "recommended": model.get("recommended", False),
            "supported": model_supported(model),
            "installed": installed,
            "installed_note": _installed_why,
            "installed_bytes": installed_bytes(model, path),
            "module_installed": module_installed(model["module"]),
        })
    return {"models": out, "models_dir": MODELS_DIR}


def do_get_defaults(params):
    return {"defaults": DEFAULTS, "presets": PRESETS,
            "recommended": {m: recommended_id(m)
                            for m in ("sam2", "matanyone2", "corridorkey",
                                      "vitmatte")}}


def do_list_exr_compressions(params):
    return {"compressions": list_exr_compressions(),
            "default": exporters.DEFAULT_EXR_COMPRESSION,
            "default_dwa_quality": exporters.DEFAULT_DWA_QUALITY}


# 下载管理器（单例，桥进程内常驻；并行任务跑在线程里，进度走事件）。
_download_manager = None
_download_lock = threading.Lock()


def _manager():
    global _download_manager
    with _download_lock:
        if _download_manager is None:
            _download_manager = DownloadManager(
                MODELS_DIR, max_parallel=3, on_progress=_on_download_progress)
        return _download_manager


def _on_download_progress(task):
    total = task.total or 0
    percent = (task.downloaded / total * 100) if total else 0
    _emit({"event": "downloadProgress", "data": {
        "model_id": task.model["id"],
        "status": task.status,
        "downloaded": task.downloaded, "total": total,
        "percent": round(percent, 1),
        "speed_bps": task.speed_bps,
        "error": task.error,
        "message": getattr(task, "message", ""),
        "already_installed": bool(getattr(task, "already_installed", False)),
    }})


def do_download_model(params):
    model = by_id(params.get("model_id", ""))
    if model is None:
        raise BridgeError("MODEL_UNKNOWN",
                          "不认识这个模型：%s" % (params.get("model_id") or "（没给模型名）"))
    # 已装且校验通过：直接回报已安装，不重下；门控模型手动装好后
    # 点下载也走这里，不会误报“门控下不了”。
    installed_ok, installed_why = _manager().check_installed(model)
    if installed_ok:
        task = _manager().start(model)  # 只登记 done 状态，不起下载
        return {"model_id": model["id"], "status": "already_installed",
                "message": installed_why,
                "downloaded": task.downloaded, "total": task.total}
    if model.get("dir"):
        # 目录型权重（HF transformers 目录）没有单文件直链：下载器只会
        # 建一个 .part 再报没有链接，干脆在这里讲清楚怎么装。
        raise BridgeError(
            "MODEL_MANUAL",
            "模型 %s 是目录型权重，应用内没有单文件下载直链：\n"
            "把整个 %s 目录（%s）拷到 models/%s/ 里再试。\n%s"
            % (model["name"], model["file"], model["remark"],
               model["module"], model.get("source_note") or ""))
    if model.get("gated"):
        # B10：以前说“批了之后 hf auth login 登录一次再回来下载”——
        # 是假承诺。下载器是 urllib 裸请求，没有任何 Authorization /
        # token 逻辑，批了权限也照样 401，只能手动下载。
        raise BridgeError(
            "MODEL_GATED",
            "模型 %s 是门控模型，应用内下不了：要先在 Hugging Face 申请权限，"
            "批了之后手动去仓库页面下载 %s，放到 models/%s/ 里。\n"
            "应用内下载不支持登录/token，别在这里等。" % (
                model["name"], model["file"], model["module"]))
    task = _manager().start(model)
    if task.status == "done" and task.already_installed:
        return {"model_id": model["id"], "status": "already_installed",
                "message": task.message,
                "downloaded": task.downloaded, "total": task.total}
    return {"model_id": model["id"], "status": "started"}


def do_get_download_status(params):
    return {"downloads": _manager().all_status()}


def do_pause_download(params):
    task = _manager().pause(params.get("model_id", ""))
    return {"model_id": params.get("model_id"), "status": task.status if task else "idle"}


def do_cancel_download(params):
    task = _manager().cancel(params.get("model_id", ""))
    return {"model_id": params.get("model_id"), "status": task.status if task else "idle"}


def _error_response(req_id, method, params, e, task=None):
    """异常 → NDJSON 错误回包（长/短请求共用一份，别写两遍漂移）。
    OSError 按 errno 分码：磁盘满/没权限/路径太长都讲中文人话，
    别一律 INTERNAL_ERROR。"""
    if isinstance(e, BridgeError):
        _log_error(params.get("window"), method, e.code, e.message)
        payload = {"code": e.code, "message": e.message}
        if e.code == "TASK_STOPPED" and task is not None:
            payload["partial"] = dict(task["partial"])
        return {"id": req_id, "ok": False, "error": payload}
    if isinstance(e, OSError) and e.errno in (errno.ENOSPC, errno.EFBIG):
        # EFBIG：文件太大写不下（FAT32 单文件 4GB 上限等），
        # 第3轮磁盘满模拟实测以前冒泡成英文 INTERNAL_ERROR。
        code, message = "DISK_FULL", (
            "磁盘满了/文件太大，写不进去了：%s\n"
            "腾点地方再试（解帧、导出都要几百 MB 到几 GB）；"
            "U 盘/移动硬盘如果是 FAT32，单个文件不能超过 4GB，"
            "换 NTFS/exFAT 的盘再试。" % e)
    elif isinstance(e, OSError) and e.errno in (
            errno.EACCES, errno.EPERM, errno.EBUSY):
        code, message = "NO_WRITE_PERMISSION", (
            "没有写入权限，写不进去：%s\n"
            "换个能写的地方（比如换个输出目录），或者右键文件夹看"
            "一下是不是只读/被别的程序占住了。" % e)
    elif isinstance(e, OSError) and e.errno == errno.ENAMETOOLONG:
        code, message = "PATH_TOO_LONG", (
            "路径太长了，写不进去：%s\n"
            "Windows 路径上限是 260 个字符，把视频/输出目录挪到"
            "磁盘根目录下短路径再试。" % e)
    elif isinstance(e, OSError) and e.errno in (
            errno.ENOTDIR, errno.EISDIR, errno.EROFS, errno.ELOOP,
            errno.EINVAL, errno.ENOENT, errno.EEXIST):
        # 路径不对类（输出目录填在文件下面、目录是只读的……）：
        # 以前冒泡成英文 INTERNAL_ERROR，用户看不懂哪错了。
        code, message = "PATH_INVALID", (
            "路径用不了：%s\n"
            "检查一下选的文件夹对不对：是不是选到了文件下面、"
            "只读目录，或者路径里有不存在的上级文件夹。" % e)
    else:
        log("method %s failed: %r" % (method, e))
        code, message = "INTERNAL_ERROR", "内部错误：%s（看桥日志）" % e
    _log_error(params.get("window"), method, code, str(e))
    return {"id": req_id, "ok": False,
            "error": {"code": code, "message": message}}


def _run_task(req_id, method, fn, params, task):
    """长任务的工作线程：跑完/失败/被停都回包，然后清掉 _current_task。
    主循环继续读 stdin，stopTask 才能在任务跑着的时候进来。

    第 27 轮补（竞态，D-6 的另一半）：回包和清槽的顺序必须是
    “先清槽、再发回包”。以前是先 _emit 再在 finally 里 finish_task，
    客户端收到回包马上发下一个请求时，主循环可能抢在工作线程的
    finally 之前处理——槽还没清，新请求被误报 TASK_ALREADY_RUNNING
    （test_export_bad_params 时有时无地失败就是这个原因）。
    outcome 还是先写（D-6：do_stop_task 靠它区分 finished/stopped），
    只是 _emit 移到 finish_task 之后。
    """
    response = None
    try:
        # stop 竞态兜底：stopTask 若在占位后、thread 赋值前进来，
        # 会清槽并置 finished；这里发现就直接收尾不真跑，避免
        # 槽已空但任务照样启动、与下一个长任务并发。
        if task["finished"].is_set() or task["stop_event"].is_set():
            task["outcome"] = "stopped"
            response = {"id": req_id, "ok": False, "error": {
                "code": "TASK_STOPPED",
                "message": "任务还没开始就被停止了。"}}
            return
        result = normalize_result(run_with_sources(method, fn, dict(params)), params)
        task["outcome"] = "ok"  # D-6：先写 outcome 再发回包
        response = {"id": req_id, "ok": True, "result": result}
    except BridgeError as e:
        # D-6：被停的任务 outcome 是 stopped，别的错是 error。
        task["outcome"] = ("stopped" if e.code == "TASK_STOPPED" else "error")
        response = _error_response(req_id, method, params, e, task=task)
    except Exception as e:  # noqa: BLE001 - 桥不能因为一个请求崩掉
        task["outcome"] = "error"
        response = _error_response(req_id, method, params, e, task=task)
    finally:
        # 先清槽再发回包（见上面 docstring）：客户端读到回包时槽已空，
        # 紧接着的下一个请求不会撞 TASK_ALREADY_RUNNING。
        finish_task(task)
        if response is not None:
            _emit(response)


from source_video import (
    materialize_source_frame, open_source, source_frame, run_with_sources)
from source_sequence import inspect_sequence

# 单帧预览允许的方法：看单帧时任何节点不用手动跑、调参实时看
# 单帧（CC 2026-12-19），C++ 递归算上游、每步发一个 nodePreview
# 查询；全序列/导出才跑长任务。导出/粗选跟踪/Roto/导入序列
# 不走这里，各有专用预览/运行方式，不许借这条通道绕过长任务互斥。
# loaderFrame 不是桥方法表里的老方法：它把导入节点当前帧解码成
# 单帧文件（source_video.materialize_source_frame），给下游单帧算。
NODE_PREVIEW_METHODS = frozenset({
    "colorCorrector", "ocioColorSpace", "gamut", "colorSpace",
    "merge", "polygonMask", "ellipseMask", "rectangleMask",
    "cleanPlate", "deltaKeyer", "erodeDilate", "corridorKeyMatte",
    "matanyone2Matte", "vitmatteRefine", "modelNode", "loaderFrame",
    # 样本推理单帧自动算上屏（CC 单帧规矩）；样本训练是长任务，
    # 不许借预览通道跑。
    "copycatInference",
})
# 预览专用锁：调参连发时只算一帧，上一帧没算完直接回
# PREVIEW_BUSY 让界面丢掉这一发/稍后重发，不排队堆积旧帧。
_node_preview_lock = threading.Lock()


def do_node_preview(params):
    """nodePreview：params={method: 原桥方法, params: 内层 params}。

    内层已由 C++ 按单帧约定构建：输入是单帧文件 pattern，或
    全序列 pattern + timeline_in=timeline_out=全局帧 +
    input_origins 各路 origin，out_dir=独立预览缓存目录，
    不带 sources。这里只做校验/互斥/转发，不另写一份业务；
    内层方法的中文报错原样透传。"""
    method = params.get("method")
    if not isinstance(method, str) or method not in NODE_PREVIEW_METHODS:
        raise BridgeError(
            "PREVIEW_UNSUPPORTED",
            "单帧预览不支持这个方法：%s。导出、粗选跟踪、Roto、"
            "导入序列不走单帧预览，各有专用预览/运行方式；"
            "全序列运行请用原来的运行按钮。"
            % (method if isinstance(method, str) and method
               else "（没给方法名）"))
    inner = params.get("params")
    if not isinstance(inner, dict):
        raise BridgeError(
            "PARAM_INVALID",
            "单帧预览没给内层参数（params 必须是对象）：界面会按"
            "单帧约定组好再发，手动调用请传 {method, params}。")
    if not _node_preview_lock.acquire(blocking=False):
        raise BridgeError(
            "PREVIEW_BUSY",
            "上一帧预览还在算，这一帧先不算：等它回来再调参/切帧。")
    try:
        running = current_task()
        if running is not None:
            finished = (running.get("finished")
                        if isinstance(running, dict) else None)
            if finished is None or not finished.is_set():
                raise BridgeError(
                    "TASK_ALREADY_RUNNING",
                    "已经有一个任务在跑（%s），单帧预览等它跑完"
                    "或者点“停止”再看。"
                    % (running.get("method")
                       if isinstance(running, dict) else "?"))
        # 剥掉长任务的原片路由键：预览内层已是单帧文件 pattern，
        # 带 sources/input_origin/input_count 会误触
        # run_with_sources 的整段解码语义。input_origins（各路
        # origin）是单帧切片要用的，保留。复制一份，不改原 dict。
        inner = {key: value for key, value in inner.items()
                 if key not in ("sources", "input_origin", "input_count")}
        fn = (materialize_source_frame if method == "loaderFrame"
              else METHODS.get(method))
        if fn is None:
            raise BridgeError(
                "PREVIEW_UNSUPPORTED",
                "单帧预览不支持这个方法：%s（桥里没有这个方法）。"
                "导出、粗选跟踪、Roto、导入序列不走单帧预览，"
                "各有专用预览/运行方式。" % method)
        started = time.perf_counter()
        result = fn(inner)
        # 外层 params 没有 node_id，_run_short 的 normalize_result
        # 按外层补不上 outputs；这里按内层 node_id/out_dir 补，
        # 已有 outputs 的只补 node_id，老字段原样保留。
        result = normalize_result(result, inner)
        if not isinstance(result, dict):
            result = {"result": result}
        result["preview_ms"] = round(
            (time.perf_counter() - started) * 1000, 1)
        return result
    finally:
        _node_preview_lock.release()


METHODS = {
    'sourceFrame': source_frame,
    'openSource': open_source,
    'inspectSequence': inspect_sequence,
    "ping": do_ping,
    "listModules": do_list_modules,
    "getModelStatus": do_get_model_status,
    "getDefaults": do_get_defaults,
    "listExrCompressions": do_list_exr_compressions,
    "importVideo": do_import_video,
    "sam2Track": do_sam2_track,
    "sam2Preview": do_sam2_preview,
    "matanyone2Matte": do_matanyone2_matte,
    "corridorKeyMatte": do_corridorkey_matte,
    "vitmatteRefine": do_vitmatte_refine,
    "applyRefined": do_apply_refined,
    "export": do_export,
    "downloadModel": do_download_model,
    "getDownloadStatus": do_get_download_status,
    "pauseDownload": do_pause_download,
    "cancelDownload": do_cancel_download,
    "stopTask": do_stop_task,
    "pauseTask": do_pause_task,
    "resumeTask": do_resume_task,
    "getErrorLog": do_get_error_log,
    # 节点化第一阶段：导入节点 / 四个色彩节点 / 工程存读。
    "loaderNode": do_loader_node,
    "colorCorrector": do_color_corrector,
    "ocioColorSpace": do_ocio_color_space,
    "gamut": do_gamut,
    "colorSpace": do_color_space,
    "merge": do_merge,
    "polygonMask": do_polygon_mask,
    "ellipseMask": do_ellipse_mask,
    "rectangleMask": do_rectangle_mask,
    "cleanPlate": do_clean_plate,
    "deltaKeyer": do_delta_keyer,
    "modelNode": do_model_node,
    # Roto 画笔：单帧预览（只读通道）/ 分段传播 / 冻结与解冻。
    "rotoBrushPreview": do_roto_preview,
    "rotoBrushRefinePreview": do_roto_refine_preview,
    "rotoBrush": do_roto_brush,
    "rotoBrushFreeze": do_roto_freeze,
    "rotoBrushApplyPost": do_roto_apply_post,
    "rotoBrushUnfreeze": do_roto_unfreeze,
    "erodeDilate": do_erode_dilate,
    # 样本学习（CopyCat 式）：训练长任务 / 推理逐帧 / 只读信息查询。
    # CorridorKey 自动档具体值查询（面板显示，只读）。
    "corridorKeyAuto": do_corridor_key_auto,
    "copycatTrain": do_copycat_train,
    "copycatInference": do_copycat_inference,
    "copycatInfo": do_copycat_info,
    # 单帧预览查询：内层方法见 NODE_PREVIEW_METHODS，只读通道。
    "nodePreview": do_node_preview,
    "saveProject": do_save_project,
    "loadProject": do_load_project,
}


# 只读请求：长任务跑着时也要能立刻处理（模型管理打开看状态、
# 下载进度、错误日志），不占长任务位、不等长任务。
# loadProject 不在只读通道：它必须和 saveProject 保序（控制队列），
# 否则连点保存→打开时打开可能先跑，读到旧工程还以为是新存的。
READONLY_METHODS = {"ping", "listModules", "getModelStatus", "getDefaults",
                    "listExrCompressions", "getDownloadStatus", "getErrorLog",
                    # 预览自己有一把会话锁、内部串行；有长任务在跑时
                    # do_sam2_preview 会直接回 TASK_ALREADY_RUNNING，
                    # 所以放只读通道不会和任务抢 GPU，也不挡停止/存工程。
                    "sam2Preview", "rotoBrushPreview", "rotoBrushRefinePreview",
                    "rotoBrushUnfreeze", "rotoBrushApplyPost",
                    # nodePreview 自己有一把预览锁、内部串行；有长任务
                    # 在跑时 do_node_preview 直接回 TASK_ALREADY_RUNNING，
                    # 放只读通道不占长任务位、也不挡停止/存工程。
                    "nodePreview", "copycatInfo", "corridorKeyAuto",
                    "sourceFrame", "openSource", "inspectSequence"}
# 控制请求（暂停/继续/停止/保存工程等）：互相之间要保序（先暂停
# 后继续、连点保存→另存为不能乱序）。以前每请求一线程+一把锁，
# 锁只互斥不保序，谁先抢到谁先跑（审计实测）。改单队列一个
# 工作线程，dispatch 在主线程按收到顺序入队；不挡只读请求——
# stopTask 等工作线程收尾最长 10 秒，这期间 getModelStatus 照样回。
_control_queue = queue.Queue()
_control_worker_started = False
_control_worker_lock = threading.Lock()

# 下载操作（开始/暂停/取消）必须按发出的顺序执行：第三轮实测，
# downloadModel 以前走只读通道、pause/cancel 走控制锁，快速连点
# “下载→取消”时取消可能先处理（任务还不存在，回 idle），随后
# 下载才真正开始——用户明明取消了，后台却在下。反过来“取消→下载”
# 也会乱序。改成单队列一个工作线程按序执行；它不占控制锁，
# downloadModel 算 sha256 的几秒不会挡住 stopTask。
DOWNLOAD_METHODS = {"downloadModel", "pauseDownload", "cancelDownload"}
_download_queue = queue.Queue()
_download_worker_started = [False]
_control_worker_started_flag = [False]


def _run_short(req_id, method, fn, params):
    try:
        result = normalize_result(fn(params), params)
        _emit({"id": req_id, "ok": True, "result": result})
    except Exception as e:  # noqa: BLE001 - 桥不能因为一个请求崩掉
        _emit(_error_response(req_id, method, params, e))


def _queue_worker(work_queue):
    while True:
        item = work_queue.get()
        try:
            _run_short(*item)
        finally:
            work_queue.task_done()


def _enqueue_ordered(work_queue, started_flag, item):
    # started_flag 是 [bool]，两个队列共用这套启动逻辑。
    with _control_worker_lock:
        if not started_flag[0]:
            started_flag[0] = True
            threading.Thread(target=_queue_worker, args=(work_queue,),
                             daemon=True, name="ordered-control").start()
    work_queue.put(item)


def _handle_short(req_id, method, fn, params):
    """短请求在自己的线程里跑：主循环只读 stdin 分发，长任务和
    stopTask 的 join 都挡不住只读请求。回包可能乱序，靠 id 对应
    （NDJSON 协议本来就带 id，C++ 侧按 id 收）。
    下载操作例外：进单队列保序（见 DOWNLOAD_METHODS 上面的说明）。"""
    if method in DOWNLOAD_METHODS:
        _enqueue_ordered(_download_queue, _download_worker_started,
                         (req_id, method, fn, params))
    elif method in READONLY_METHODS:
        _run_short(req_id, method, fn, params)
    else:
        _enqueue_ordered(_control_queue,
                         _control_worker_started_flag,
                         (req_id, method, fn, params))


def dispatch_request(req):
    """分发一个已解析的请求对象（main 和单测共用）。"""
    # D-2：合法 JSON 但不是对象（比如 [1, 2]、"abc"、42）——
    # 以前直接 req.get() 打崩整个桥进程，界面跟着断连。
    if not isinstance(req, dict):
        _emit({"id": None, "ok": False,
               "error": {"code": "BAD_JSON",
                         "message": "请求必须是一个 JSON 对象，收到的是：%s"
                         % type(req).__name__}})
        return
    req_id = req.get("id")
    # D-17：id 必须是整数（字符串 id "12" 不认）。
    if req_id is not None and (isinstance(req_id, bool)
                               or not isinstance(req_id, int)):
        _emit({"id": None, "ok": False,
               "error": {"code": "BAD_JSON",
                         "message": "请求 id 必须是整数，收到的是：%r" % (req_id,)}})
        return
    method = req.get("method", "")
    if not isinstance(method, str):
        # method 是列表/对象时 METHODS.get() 抛 unhashable，
        # 以前直接打崩整个桥进程，界面跟着断连（第二轮实测）。
        _emit({"id": req_id, "ok": False,
               "error": {"code": "BAD_JSON",
                         "message": "请求 method 必须是文字，收到的是：%s"
                         % type(method).__name__}})
        return
    params = req.get("params") or {}
    if not isinstance(params, dict):
        _emit({"id": req_id, "ok": False,
               "error": {"code": "BAD_JSON",
                         "message": "请求 params 必须是一个 JSON 对象。"}})
        return
    fn = METHODS.get(method)
    if fn is None:
        _emit({"id": req_id, "ok": False, "error": {
            "code": "METHOD_UNKNOWN",
            "message": "桥没有这个方法：%s（Phase 1 未接通）" % method}})
        return
    if method in LONG_METHODS:
        # 长任务放工作线程跑、只占一个任务位（互斥不变）；
        # 主循环继续读 stdin，stopTask/只读请求才能进来。
        task = try_start_task(req_id, method, params.get("node_id"))
        if task is None:
            cur = current_task()
            _emit({"id": req_id, "ok": False, "error": {
                "code": "TASK_ALREADY_RUNNING",
                "message": "已经有一个任务在跑（%s），等它跑完"
                "或者点“停止”再开始。" % (cur["method"] if cur else "?")}})
            return
        thread = threading.Thread(
            target=_run_task, args=(req_id, method, fn, params, task),
            daemon=True)
        task["thread"] = thread
        thread.start()
        return
    # 短请求不在主循环里跑：downloadModel 校验已装模型要算
    # sha256（大文件几秒）、stopTask 要等收尾（最长 10 秒），
    # 会把后面的只读请求全挡住。保序类（下载/控制）在主线程
    # 直接入队（入队顺序=收到顺序），只读类起线程立刻跑。
    if method in READONLY_METHODS:
        threading.Thread(target=_handle_short,
                         args=(req_id, method, fn, params),
                         daemon=True).start()
    else:
        _handle_short(req_id, method, fn, params)


def main():
    tools = os.path.join(APP_DIR, 'tools', 'ffmpeg')
    if os.path.isfile(os.path.join(tools, 'ffmpeg.exe')):
        os.environ['PATH'] = tools + os.pathsep + os.environ.get('PATH', '')
    log("MatteBox bridge %s started, app_dir=%s" % (VERSION, APP_DIR))
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            req = json.loads(line)
        except (ValueError, RecursionError):
            _emit({"id": None, "ok": False,
                   "error": {"code": "BAD_JSON", "message": "请求不是合法 JSON"}})
            continue
        try:
            dispatch_request(req)
        except Exception as e:  # noqa: BLE001 - 一行坏请求不能打崩桥
            log("dispatch failed: %r" % (e,))
            try:
                _emit({"id": req.get("id") if isinstance(req, dict) else None,
                       "ok": False,
                       "error": {"code": "INTERNAL_ERROR",
                                 "message": "内部错误：%s（看桥日志）" % e}})
            except Exception:
                pass
    log("MatteBox bridge exiting (stdin closed)")


if __name__ == "__main__":
    main()
