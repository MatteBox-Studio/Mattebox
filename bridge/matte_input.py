# -*- coding: utf-8 -*-
"""抠像输入准备：时间线截取段拼临时视频、临时视频校验、ffprobe 数帧。

从 matte_tasks.py 拆出来（2026-12-16）：入/出点要限制实际跑的帧范围后，
这段“帧文件夹 → 一段视频”的准备工作变多，单独放一个文件，抠像任务
（matte_tasks.py）只管调模型和校验结果。
"""
from __future__ import annotations

import hashlib
import os
import subprocess

from common import (
    BridgeError, _check_sequence_contiguous, _expand_pattern, log,
)
from process_tools import _remove_quiet
from task_control import _check_stop, _run_interruptible


def _matte_input_valid(tmp, expected_frames):
    """临时视频能不能用：ffprobe 数出来的帧数必须和帧文件夹里一样。
    只比 mtime 不够——上次拼到一半被停掉/被杀掉会留半截文件，
    mtime 比帧还新，以前会直接复用它，抠出来是坏片还不报错。
    读不出帧数就当不能用，重拼一段（慢几秒，好过出坏片）。"""
    try:
        proc = _run_interruptible(
            ["ffprobe", "-v", "error", "-select_streams", "v:0",
             "-show_entries", "stream=nb_frames", "-of", "csv=p=0", tmp],
            timeout=30, label="拼临时视频")
        if proc.returncode != 0:
            return False
        return int(proc.stdout.strip()) == expected_frames
    except BridgeError as e:
        if e.code == "TASK_STOPPED":
            raise
        return False
    except (OSError, ValueError, subprocess.SubprocessError):
        return False


def _synth_matte_input_video(frame_dir, video, fps, start_frame=0,
                             end_frame=-1):
    """导入截了范围时（R13-2），抠像不能直接喂原片视频：MatAnyone2
    要的是视频 + 视频第一帧的 mask，而 mask 是截取段第一帧的——
    直接喂原片，mask 对的是原片第 N 帧，抠出来全程错位还不报错。
    这里用解出来的帧拼一段临时视频（CRF 16，接近无损）喂给抠像，
    帧号和 mask 就对上了。帧没变过就不重拼（按最新帧的 mtime 判断，
    再加 ffprobe 帧数校验——半截文件 mtime 也比帧新，不能只信 mtime）。
    拼失败/被停掉时把半截临时视频删掉，别留给下次复用。

    start_frame/end_frame：时间线入/出点（帧文件夹下标）。只拼这一段，
    MatAnyone2 就只跑这一段；整段时 start=0、end=-1。
    """
    stem = os.path.splitext(os.path.basename(video or "clip"))[0]
    try:
        _fps_key = float(fps) if fps else 25.0
    except (TypeError, ValueError, OverflowError):
        _fps_key = 25.0
    if _fps_key <= 0 or _fps_key != _fps_key \
            or abs(_fps_key) == float("inf"):
        _fps_key = 25.0
    # 临时名带唯一后缀（帧目录+帧率+入/出点的哈希）：以前固定叫
    # <视频名>_matte_input.mp4，会覆盖用户同名文件；复用也不看
    # fps，改了帧率还拿旧视频。哈希名避开覆盖、复用键带 fps 和范围。
    # R20：别用裸 glob 读 frame_*.png——混进 frame_0005_backup.png
    # 也会被数成一帧，ffprobe 校验的帧数就对不上，每次都重拼。
    # 走 _expand_pattern，只认纯数字帧号。
    frames = _expand_pattern(os.path.join(frame_dir, "frame_%04d.png"))
    if not frames:
        raise BridgeError(
            "NO_FRAME_DIR",
            "帧文件夹里一帧都没有：先在导入页重新导入一次视频。")
    # 中间缺号时 ffmpeg 按 pattern 读到缺口就停，临时视频悄悄
    # 少尾巴帧、抠像全程错位还不报错。先查连续（第2轮）。
    _check_sequence_contiguous(
        frames, "帧文件夹", os.path.join(frame_dir, "frame_%04d.png"))
    # 时间线入/出点：只拼这一段，MatAnyone2 就只跑这一段。
    if start_frame >= len(frames):
        raise BridgeError(
            "PARAM_INVALID",
            "起始帧 %d 超出范围：素材共 %d 帧（0 到 %d）。"
            % (start_frame, len(frames), len(frames) - 1))
    if end_frame < 0:
        end_frame = len(frames) - 1
    if end_frame >= len(frames) or end_frame < start_frame:
        raise BridgeError(
            "PARAM_INVALID",
            "结束帧 %d 不对：素材共 %d 帧（0 到 %d），起始帧是 %d。"
            % (end_frame, len(frames), len(frames) - 1, start_frame))
    segment = frames[start_frame:end_frame + 1]
    _digest = hashlib.sha1(
        ("%s|%s|%d|%d" % (os.path.realpath(frame_dir), _fps_key,
                          start_frame, end_frame))
        .encode("utf-8")).hexdigest()[:12]
    tmp = os.path.join(os.path.dirname(frame_dir) or ".",
                       "%s_matte_input_%s.mp4" % (stem, _digest))
    try:
        fps_f = float(fps) if fps else 25.0
    except (TypeError, ValueError, OverflowError):
        fps_f = 25.0
    if fps_f <= 0 or fps_f != fps_f or abs(fps_f) == float("inf"):
        fps_f = 25.0
    try:
        newest = max(os.path.getmtime(f) for f in segment)
    except OSError:
        # 另一个 MatteBox 正在重导同一段视频、帧文件夹被改写：
        # 当旧的，复用已有的临时视频（和旧 mask 是一套的），别去读
        # 一半新一半旧的帧。
        newest = 0
    if os.path.isfile(tmp) and os.path.getmtime(tmp) >= newest:
        if _matte_input_valid(tmp, len(segment)):
            log("抠像输入是截取段：复用临时视频 %s" % tmp)
            return tmp
        log("抠像输入是截取段：旧临时视频帧数对不上，重拼一段 %s" % tmp)
    pattern = os.path.join(frame_dir, "frame_%04d.png")
    ffmpeg_err = ""
    try:
        # R14-3：yuv420p 要求宽高都是偶数，1919x1079 这种奇数边
        # 会直接报错；改 yuv444p（无色度抽样，奇数边也能编，画质
        # 还更好），反正是临时文件，大一点没关系。
        _check_stop("拼临时视频")
        proc = _run_interruptible(
            ["ffmpeg", "-y", "-v", "error", "-framerate", str(fps_f),
             # A-S1：image2 输入默认从 frame_0001.png 开始读，
             # frame_0000.png 会被漏掉，拼出来的临时视频少第一帧。
             "-start_number", str(start_frame),
             "-i", pattern,
             # 只编入/出点这一段：pattern 后面的帧不读。
             "-frames:v", str(len(segment)),
             "-c:v", "libx264", "-crf", "16",
             "-pix_fmt", "yuv444p", tmp],
            timeout=600, label="拼临时视频")
        if proc.returncode == 0 and os.path.isfile(tmp):
            if not _matte_input_valid(tmp, len(segment)):
                _remove_quiet(tmp)
                raise BridgeError(
                    "VIDEO_EXTRACT_FAILED",
                    "拼出的临时视频帧数和帧文件夹对不上（帧文件夹 "
                    "%d 帧，入/出点这段 %d 帧），抠像会错位，已删掉临时视频。"
                    "重新导入一次素材再抠。"
                    % (len(frames), len(segment)))
            log("抠像输入是截取段：已用解出的帧拼临时视频 %s" % tmp)
            return tmp
        ffmpeg_err = (proc.stderr or "").strip()[-500:]
    except BridgeError:
        # 停止要原样抛上去，别被下面当成“没 ffmpeg”走 OpenCV 兜底
        # 继续拼——用户都点了停止了，兜底也是白拼。
        # 半截临时视频要删掉：不删的话它 mtime 比帧新，下次会被复用。
        _remove_quiet(tmp)
        raise
    except FileNotFoundError:
        ffmpeg_err = "没找到 ffmpeg"
    # 没有 ffmpeg：OpenCV 兜底写一段 mp4v 编码的临时视频。
    # 兜底里任何一步失败，半截临时视频也要删掉，原因同上。
    try:
        import cv2
        first = cv2.imread(segment[0])
        if first is None:
            raise BridgeError("VIDEO_EXTRACT_FAILED",
                              "读不出第一帧，没法拼临时视频。")
        h, w = first.shape[:2]
        vw = cv2.VideoWriter(tmp, cv2.VideoWriter_fourcc(*"mp4v"),
                             fps_f, (w, h))
        if not vw.isOpened():
            raise BridgeError("VIDEO_EXTRACT_FAILED",
                              "写不出临时视频：%s" % tmp)
        for i, f in enumerate(segment):
            _check_stop("拼临时视频")
            img = cv2.imread(f)
            if img is None:
                # 读不出的帧不能悄悄跳过——少一帧后面全错位一帧，
                # 还不如直接报错让用户重导。
                vw.release()
                raise BridgeError(
                    "VIDEO_EXTRACT_FAILED",
                    "第 %d 帧读不出来，没法拼临时视频：%s\n"
                    "先在导入页重新导入一次。" % (i, f))
            vw.write(img)
        vw.release()
        log("抠像输入是截取段：ffmpeg 不在，用 OpenCV 拼了临时视频 %s" % tmp)
        return tmp
    except BridgeError:
        # 兜底里读帧失败/被停掉：半截临时视频删掉，别留给下次复用。
        _remove_quiet(tmp)
        raise
    except ImportError:
        _remove_quiet(tmp)
        raise BridgeError(
            "NO_EXTRACT_TOOL",
            "导入截了范围，抠像要先拼一段临时视频，但没有 ffmpeg 也没有 "
            "OpenCV。%s\n要么装 ffmpeg，要么回导入页选整段再跟踪。"
            % ffmpeg_err)


def _probe_video_frames(video):
    """ffprobe 数视频帧数（nb_frames 元数据）；数不出来回 None。"""
    if not video or not os.path.isfile(video):
        return None
    try:
        proc = _run_interruptible(
            ["ffprobe", "-v", "error", "-select_streams", "v:0",
             "-show_entries", "stream=nb_frames", "-of", "csv=p=0",
             video], timeout=60, label="抠像")
        value = int((proc.stdout or "").strip())
        return value if value > 0 else None
    except Exception:
        return None
