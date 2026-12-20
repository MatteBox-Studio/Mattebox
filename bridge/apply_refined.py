# -*- coding: utf-8 -*-
"""精修合并：把精修页修过的帧合并进导出用的 alpha 序列（+去溢色前景）。

第 27 轮从 export_validation.py 拆出来：导出校验只管“导出参数对不对”，
精修结果怎么合并是精修的事，不该堆在导出校验文件里。
"""
from __future__ import annotations

import os
import re
import shutil

from common import (BridgeError, _as_int, _check_sequence_contiguous,
                    _check_str, _expand_pattern)
from task_control import _check_stop, _set_partial


def _frame_no(path):
    # 大小写不敏感：alpha_%04d.PNG 以前帧号全取 -1，合并出的
    # 文件名和返回的 pattern 对不上，导出一帧都找不到还报成功。
    m = re.search(r"(\d+)\.png$", os.path.basename(path), re.IGNORECASE)
    return int(m.group(1)) if m else -1


def _image_size(path):
    try:
        from PIL import Image
        with Image.open(path) as img:
            img.load()  # 真解码：头对身子截断的坏帧也要拦
            return img.size
    except Exception:
        return None


def do_apply_refined(params):
    """把精修结果应用到导出（B1）：精修页只修了几帧关键帧，精修出的
    alpha 在 <outDir>/refined/alpha_%04d.png；导出页读的是抠像出的
    alpha 序列，两边没连起来，精修白做、全程没提示。
    这个方法把抠像 alpha 全拷一份到 <out>/refined_merged/，再用精修过
    的帧按帧号覆盖，返回合并后的 pattern；导出页改用这个 pattern。
    没精修过的帧仍用原 alpha，不丢帧。"""
    import glob
    import re
    import shutil
    alpha_pattern = params.get("alpha_pattern", "")
    refined_dir = params.get("refined_dir", "")
    out_dir = params.get("out_dir", "")
    for _v, _label in ((alpha_pattern, "alpha 序列路径"),
                       (refined_dir, "精修目录"), (out_dir, "合并输出目录")):
        if _v is not None:
            _check_str(_v, _label)
    if params.get("fg_pattern") is not None:
        _check_str(params.get("fg_pattern"), "前景序列路径")
    if not alpha_pattern or not refined_dir or not out_dir:
        raise BridgeError("PARAM_INVALID",
                          "应用精修要给 alpha_pattern / refined_dir / out_dir，"
                          "缺了一个。先跑完抠像和精修再点。")
    if os.path.isfile(out_dir):
        raise BridgeError("PARAM_INVALID",
                          "合并输出目录不是文件夹，是一个文件：%s" % out_dir)
    matte_files = _expand_pattern(alpha_pattern)
    if matte_files:
        _check_sequence_contiguous(matte_files, "抠像 alpha 序列",
                                   alpha_pattern)
    if not matte_files:
        raise BridgeError("EXPORT_NO_FRAMES",
                          "没找到抠像出的 alpha 序列：%s" % alpha_pattern)
    # 精修合并也遵守时间线窗口。输入帧号保留用于匹配精修帧，合并
    # 输出重新从 0 编号；C++ outputs.origin 记录窗口的全局起点。
    start = _as_int(params, "start_frame", 0, 0, 10 ** 9, "起始帧")
    end = _as_int(params, "end_frame", -1, -1, 10 ** 9, "结束帧")
    if start >= len(matte_files):
        raise BridgeError(
            "PARAM_INVALID",
            "精修合并起始帧 %d 超出 alpha 序列范围（共 %d 帧）。"
            % (start, len(matte_files)))
    if end < 0:
        end = len(matte_files) - 1
    if end >= len(matte_files) or end < start:
        raise BridgeError(
            "PARAM_INVALID",
            "精修合并帧范围不对：起始帧 %d、结束帧 %d，alpha 序列共 %d 帧。"
            % (start, end, len(matte_files)))
    matte_files = matte_files[start:end + 1]
    # R20：别用裸 glob 读 alpha_*.png——混进 alpha_0001_backup.png
    # 也会被当成一帧精修结果。走 _expand_pattern，只认纯数字帧号。
    refined_files = _expand_pattern(os.path.join(refined_dir, "alpha_%04d.png"))
    if not refined_files:
        raise BridgeError("PARAM_INVALID",
                          "精修目录里一帧精修结果都没有：%s\n"
                          "先在精修页修至少一帧再点“应用到导出”。" % refined_dir)

    merged_dir = os.path.join(out_dir, "refined_merged")
    # 第三轮：源文件不能就在合并目录里——清旧合并帧时会把源 alpha/
    # 精修帧一起删掉。正常界面里 refined/ 和 refined_merged/ 是
    # 两个目录，撞上说明目录选错了，直接讲清楚。
    _merged_abs = os.path.normcase(os.path.realpath(merged_dir))
    _fg_early = _expand_pattern(params.get("fg_pattern") or "") \
        if params.get("fg_pattern") else []
    for _src in matte_files + refined_files + _fg_early:
        if os.path.normcase(os.path.realpath(os.path.dirname(_src))) == _merged_abs:
            raise BridgeError(
                "PARAM_INVALID",
                "合并输出目录和源文件在同一个文件夹里：%s\n"
                "换一个输出目录再点“应用到导出”，不然清旧帧会删掉源文件。"
                % merged_dir)
    # matte alpha 本身先逐帧验可读+同尺寸：坏帧以前尺寸读不出
    # 就跳过校验、原样拷进合并序列假成功，导出才炸。
    matte_size = None
    for _p in matte_files:
        _size = _image_size(_p)
        if _size is None:
            raise BridgeError(
                "PARAM_INVALID",
                "抠像 alpha 有一帧读不出来，文件可能坏了：%s\n"
                "重新跑抠像再点“应用到导出”。" % _p)
        if matte_size is None:
            matte_size = _size
        elif _size != matte_size:
            raise BridgeError(
                "PARAM_INVALID",
                "抠像 alpha 帧尺寸不一致：%s 是 %dx%d，前面的是 "
                "%dx%d。重新跑抠像再点“应用到导出”。"
                % (_p, _size[0], _size[1],
                   matte_size[0], matte_size[1]))
    # B-M3：精修 alpha 必须和抠像 alpha 同尺寸、同帧号才算数。
    # 尺寸对不上（比如换了代理/换了视频重抠）就直接报错，别悄悄
    # 把错尺寸的 alpha 混进导出；帧号不在抠像序列里的精修帧
    # （比如换了截取范围重抠后，旧精修的帧号已经不在新片子里了）
    # 不计入 refined_frames——以前全算，数字是谎报的。
    matte_by_no = {_frame_no(p): p for p in matte_files}
    refined_by_no = {}
    for p in refined_files:
        no = _frame_no(p)
        if no not in matte_by_no:
            continue  # 不在抠像序列里的旧精修帧，丢弃，不计数
        size_m = _image_size(matte_by_no[no])
        size_r = _image_size(p)
        if size_r is None:
            # 坏精修帧（文本改名等）以前直接拷进合并序列当成功，
            # 导出才炸。尺寸读不出来就当坏帧拦下。
            raise BridgeError(
                "PARAM_INVALID",
                "第 %d 帧的精修 alpha 读不出来，文件可能坏了：%s\n"
                "重新精修这一帧再点“应用到导出”。" % (no, p))
        if size_m and size_r and size_m != size_r:
            raise BridgeError(
                "PARAM_INVALID",
                "第 %d 帧的精修 alpha 是 %dx%d，抠像 alpha 是 %dx%d，"
                "尺寸对不上，不能合并。\n一般是换了视频/代理/截取范围后"
                "重抠了：精修是旧片子的，重新精修这一帧再点“应用到导出”。"
                % (no, size_r[0], size_r[1], size_m[0], size_m[1]))
        refined_by_no[no] = p
    # 换截取范围重抠后旧精修失效：精修文件比抠像 alpha 还旧，
    # 说明是上一轮抠像的精修，不是这一轮的——不采用，记进 stale_frames。
    stale = 0
    for no, p in list(refined_by_no.items()):
        try:
            if (os.path.getmtime(p)
                    < os.path.getmtime(matte_by_no[no])):
                del refined_by_no[no]
                stale += 1
        except OSError:
            pass
    # 去溢色图也先验完再动任何文件（同上：坏图不能让上次合并的
    # fg 被清掉、alpha 又换成新的，两边对不上）。
    fg_pattern = params.get("fg_pattern", "")
    fg_files = _expand_pattern(fg_pattern) if fg_pattern else []
    if fg_pattern and not fg_files:
        # 以前 fg 一帧都找不到也照样返回 fg_pattern 指向空目录，
        # 导出才炸，还以为精修合并成功了。
        raise BridgeError(
            "EXPORT_NO_FRAMES",
            "没找到前景序列：%s\n检查 fg_pattern 是不是抠像出的"
            "前景序列。" % fg_pattern)
    if fg_files:
        if end >= len(fg_files):
            raise BridgeError(
                "PARAM_INVALID",
                "精修合并帧范围超出前景序列：结束帧 %d，前景共 %d 帧。"
                % (end, len(fg_files)))
        fg_files = fg_files[start:end + 1]
    fg_by_no = {_frame_no(p): p for p in fg_files}
    for _p in fg_files:
        _size = _image_size(_p)
        if _size is None:
            raise BridgeError(
                "PARAM_INVALID",
                "前景有一帧读不出来，文件可能坏了：%s\n"
                "重新跑抠像再点“应用到导出”。" % _p)
        if matte_size and _size != matte_size:
            raise BridgeError(
                "PARAM_INVALID",
                "前景帧尺寸和 alpha 对不上：%s 是 %dx%d，alpha 是 "
                "%dx%d。检查 fg_pattern 是不是同一段抠像结果。"
                % (_p, _size[0], _size[1],
                   matte_size[0], matte_size[1]))
    despilled_by_no = {}
    if fg_pattern:
        for p in _expand_pattern(
                os.path.join(refined_dir, "alpha_%04d_despilled.png")):
            m = re.search(r"alpha_(\d+)_despilled\.png$",
                          os.path.basename(p))
            if m:
                despilled_by_no[int(m.group(1))] = p
        for _no, _p in list(despilled_by_no.items()):
            if _no not in fg_by_no:
                continue
            # 去溢色图比前景旧 = 上一轮抠像的，和精修 alpha 同
            # 一条规矩：不采用（以前只查 alpha 不查去溢色，
            # 旧去溢色会盖到新前景上）。
            try:
                if os.path.getmtime(_p) < os.path.getmtime(fg_by_no[_no]):
                    del despilled_by_no[_no]
                    continue
            except OSError:
                pass
            _size_d = _image_size(_p)
            if _size_d is None:
                raise BridgeError(
                    "PARAM_INVALID",
                    "第 %d 帧的去溢色图读不出来，文件可能坏了：%s\n"
                    "重新精修这一帧再点“应用到导出”." % (_no, _p))
            _size_f = _image_size(fg_by_no[_no])
            if _size_f and _size_d != _size_f:
                raise BridgeError(
                    "PARAM_INVALID",
                    "第 %d 帧的去溢色图是 %dx%d，前景是 %dx%d，"
                    "尺寸对不上，不能合并。重新精修这一帧再点"
                    "“应用到导出”."
                    % (_no, _size_d[0], _size_d[1],
                       _size_f[0], _size_f[1]))
    try:
        os.makedirs(merged_dir, exist_ok=True)
    except OSError as e:
        raise BridgeError("PARAM_INVALID",
                          "合并输出目录建不出来：%s\n%s" % (merged_dir, e))
    # 校验全过了才清上次合并的旧帧（第三轮：以前先清后验，精修帧
    # 坏/尺寸不对时上次合并结果已被删光，工程还指着那个 pattern，
    # 导出只会报没帧）。换个更短的片子再合并，旧多余帧也要清，
    # 不然导出按 pattern 展开会把它们算进去。
    for _old in _expand_pattern(os.path.join(merged_dir, "alpha_%04d.png")):
        try:
            os.remove(_old)
        except OSError as e:
            raise BridgeError(
                "PARAM_INVALID",
                "清不掉上次合并的旧帧：%s\n%s\n文件可能被别的程序"
                "占住了，关掉再点“应用到导出”；不清掉旧尾巴会混进"
                "这次合并。" % (_old, e))
    merged = []
    used_refined = 0
    for index, src in enumerate(matte_files):
        _check_stop("应用到导出")
        _set_partial(merged=len(merged), total=len(matte_files),
                     merged_dir=merged_dir)
        no = _frame_no(src)
        dst = os.path.join(merged_dir, "alpha_%04d.png" % index)
        if no in refined_by_no:
            shutil.copyfile(refined_by_no[no], dst)
            used_refined += 1
        else:
            shutil.copyfile(src, dst)
        merged.append(dst)
    pattern = os.path.join(merged_dir, "alpha_%04d.png")
    result = {"alpha_pattern": pattern, "frames": len(merged),
              "refined_frames": used_refined,
              "stale_frames": stale,
              "merged_dir": merged_dir}
    if used_refined == 0:
        # 一帧精修都没用上（帧号不在序列里/全是旧精修）不能
        # 假装合并成功：明确 warning，导出用的还是原 alpha。
        result["warning"] = (
            "一帧精修结果都没用上（精修帧号不在当前抠像序列里，"
            "或精修比抠像旧、是上一轮的）：合并结果就是原 alpha，"
            "没有精修效果。重新精修当前片子再点“应用到导出”。")
    # B-M6：去溢色结果要进导出——despilled 图是改过 RGB 的前景，
    # 只放在 refined/ 里、导出还用抠像原版前景，等于白修。
    # refined/ 里有 <alpha 文件名>_despilled.png 的帧，就把去溢色
    # 后的前景也合并一份，导出页改用合并后的 fg_pattern。
    if fg_pattern:
        # 上次合并的旧 fg 先清（这次没去溢色图也要清，不然旧 fg
        # 还留在 merged_dir 里，拿旧 pattern 导出会用上旧前景）。
        for _old in _expand_pattern(
                os.path.join(merged_dir, "fg_%04d.png")):
            try:
                os.remove(_old)
            except OSError as e:
                raise BridgeError(
                    "PARAM_INVALID",
                    "清不掉上次合并的旧前景帧：%s\n%s" % (_old, e))
        if despilled_by_no:
            for _no, _p in despilled_by_no.items():
                if _no in fg_by_no and _image_size(_p) is None:
                    raise BridgeError(
                        "PARAM_INVALID",
                        "第 %d 帧的去溢色图读不出来，文件可能坏了：%s\n"
                        "重新精修这一帧再点“应用到导出”。" % (_no, _p))
            used_despill = 0
            for index, src in enumerate(fg_files):
                _check_stop("应用到导出")
                no = _frame_no(src)
                dst = os.path.join(merged_dir, "fg_%04d.png" % index)
                if no in despilled_by_no:
                    shutil.copyfile(despilled_by_no[no], dst)
                    used_despill += 1
                else:
                    shutil.copyfile(src, dst)
            result["fg_pattern"] = os.path.join(merged_dir, "fg_%04d.png")
            result["despilled_frames"] = used_despill
    return result

