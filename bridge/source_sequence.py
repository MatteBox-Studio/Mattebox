"""序列发现、缺号处理和离线检查。保留文件名帧号，不在素材旁生成缓存。"""
import hashlib
import os
import re
from pathlib import Path

import numpy as np

from common import BridgeError
from loader_nodes import MAX_TOTAL_FRAMES, map_frame_indices
from task_control import _check_stop, current_stop_event, emit_progress
from video_io import _natural_key

EXTENSIONS = {'.png', '.jpg', '.jpeg', '.exr', '.tif', '.tiff'}

# OpenEXR 开关在桥入口 mattebox_bridge.py 首次 import cv2 前设置；
# 这里保留 setdefault 覆盖单独 import 本模块的测试路径。
os.environ.setdefault('OPENCV_IO_ENABLE_OPENEXR', '1')


def _group(path):
    match = re.fullmatch(r'(.*?)([0-9]+)', path.stem)
    if match:
        return (match[1].casefold(), path.suffix.lower()), int(match[2])
    return None, 0


def scan(path, single=False):
    path = Path(path)
    folder = path.is_dir()
    if not folder and not path.is_file():
        raise BridgeError('FILE_NOT_FOUND', '图片文件找不到了：%s' % path)
    selected = None if folder else _group(path)[0]
    if not folder and (single or selected is None):
        return [path], _group(path)[1], ''
    groups = {}
    loose = []
    for item in (path if folder else path.parent).iterdir():
        if item.suffix.lower() not in EXTENSIONS or not item.is_file():
            continue
        key, number = _group(item)
        if key is None:
            loose.append(item)
        elif selected is None or selected == key:
            group = groups.setdefault(key, {})
            if number in group:
                raise BridgeError('NOT_A_SEQUENCE', '帧号重复：%s 和 %s' % (group[number], item))
            group[number] = item
    if not groups:
        if not loose or selected:
            raise BridgeError('NOT_A_SEQUENCE', '没有找到可用的 PNG、JPEG、TIFF 或 EXR 图片。')
        return sorted(loose, key=lambda p: _natural_key(p.name)), 0, '' 
    if len(groups) > 1:
        raise BridgeError('NOT_A_SEQUENCE', '文件夹内有多条序列，请直接选择所需序列中的任意一帧。')
    if folder and loose:
        raise BridgeError(
            'NOT_A_SEQUENCE',
            '文件夹里有文件名没有帧号的图片（比如 %s），没法确定它'
            '是哪一帧，已拒绝混入序列。把帧号补进文件名尾部'
            '（如 mask_0010.png），或把这张图移出文件夹再导入。'
            % loose[0].name)
    files = next(iter(groups.values()))
    first, last = min(files), max(files)
    if last - first >= MAX_TOTAL_FRAMES or last > 10**9:
        raise BridgeError('PARAM_INVALID', '序列帧号跨度过大，请检查素材命名或选择仅导入单张。')
    return [files.get(i) for i in range(first, last + 1)], first, next(iter(groups))[0]


def inspect_sequence(params):
    path = params.get('path')
    if not path or (not os.path.isdir(path) and Path(path).suffix.lower() not in EXTENSIONS):
        raise BridgeError('NOT_A_SEQUENCE', '请先选一张图片或序列文件夹。')
    try:
        files, first, _ = scan(path, params.get('single_image', False))
    except OSError as exc:
        raise BridgeError('FILE_NOT_FOUND', '无法扫描图片序列：%s' % exc) from exc
    missing = [first + i for i, file in enumerate(files) if file is None]
    detail = '缺 %d 帧，缺号 %s%s' % (len(missing), '、'.join(map(str, missing[:8])),
                                  '…' if len(missing) > 8 else '') if missing else '没有缺号'
    first_file = next((f for f in files if f), None)
    if first_file and first_file.suffix.lower() == '.exr':
        from exr_io import detect_color_space, header_summary, parse_exr_header
        info = parse_exr_header(first_file)
        detected, marked = detect_color_space(info)
        detail += '，EXR %s，色彩%s识别为 %s' % (
            header_summary(info), '标记' if marked else '无标记默认',
            'linear（线性）' if detected == 'linear' else 'sRGB')
    if not _group(files[0])[0]:
        detail = '无帧号，按文件名自然排序'
    return dict(missing=len(missing), message='序列识别：%d 张，%s 至 %s，%s。' % (
        len(files) - len(missing), files[0].name, files[-1].name, detail))


def sequence_stamp(files):
    digest = hashlib.sha256()
    for file in files:
        if file:
            stat = file.stat()
            digest.update(('%s:%s:%s\n' % (file.name, stat.st_size, stat.st_mtime_ns)).encode())
    return digest.hexdigest()


def read_pixels(path):
    if str(path).lower().endswith('.exr'):
        from exr_io import read_exr_rgba
        try:
            return read_exr_rgba(path)
        except ValueError as exc:
            raise BridgeError(
                'SEQUENCE_FRAME_CORRUPT',
                '无法读取 EXR 画面：%s\n%s' % (path, exc)) from exc
    # 用原始通道深度读入，中文路径由 Python 打开。
    import cv2
    try:
        pixels = cv2.imdecode(np.fromfile(path, np.uint8), cv2.IMREAD_UNCHANGED)
    except (OSError, cv2.error):
        pixels = None
    if pixels is None:
        raise BridgeError('SEQUENCE_FRAME_CORRUPT', '无法读取画面，请检查文件是否写完：%s' % path)
    if pixels.ndim == 2:
        return cv2.cvtColor(pixels, cv2.COLOR_GRAY2RGBA)
    if pixels.shape[2] == 3:
        return cv2.cvtColor(pixels, cv2.COLOR_BGR2RGBA)
    if pixels.shape[2] == 4:
        return cv2.cvtColor(pixels, cv2.COLOR_BGRA2RGBA)
    raise BridgeError('SEQUENCE_FRAME_CORRUPT', '图片通道数不支持：%s' % pixels.shape)


def sequence_mapping(files, first, lp):
    mapping = map_frame_indices(len(files), lp, timeline=True)
    previous = None
    if (lp['missing_frames'] == 'hold_previous' and mapping[0] is not None
            and files[mapping[0]] is None):
        step = 1 if lp['reverse'] else -1
        previous = next((i for i in range(mapping[0], len(files) if step > 0 else -1, step)
                         if files[i] is not None), None)
    for i, index in enumerate(mapping):
        if files[index] is not None:
            previous = index
        elif lp['missing_frames'] in ('output_black', 'sparse', 'fail'):
            # 稀疏样本：缺帧映射留 None = 无样本。fail 不再拦
            # 源序列内部缺号（那正是稀疏样本的形状），只拦
            # Global 范围超出素材尾巴。查看器/下游真读到缺帧
            # 时由 Reader 报「第 X 帧无样本」，不拿黑图冒充。
            mapping[i] = None
        elif lp['missing_frames'] == 'hold_previous' and previous is not None:
            mapping[i] = previous
        else:
            raise BridgeError('MISSING_FRAMES', '缺少源第 %d 帧，请补齐文件或选择其他缺帧处理。' % (first + index))
    return mapping


def probe_sequence(path, lp, single, allow_wait, node_id):
    stop = current_stop_event() if allow_wait and lp['missing_frames'] == 'wait' else None
    while True:
        _check_stop('等待序列帧')
        files, first, prefix = scan(path, single)
        try:
            mapping = sequence_mapping(files, first, lp)
            present_indexes = [i for i in mapping if i is not None]
            if not present_indexes:
                raise BridgeError(
                    'MISSING_FRAMES',
                    '选中的范围里一帧实际素材都没有（全是稀疏缺帧）。'
                    '检查 Trim/Global 范围，或换一个有帧的文件夹。')
            sample_index = present_indexes[0]
            sample = read_pixels(files[sample_index])
            if files.count(None):
                # 稀疏序列实际帧少，逐帧验尺寸：混进不同尺寸的
                # 样本帧要在导入时就报清，不要训练时才炸。
                for index in dict.fromkeys(mapping):
                    if index is None or index == sample_index:
                        continue
                    _check_stop('等待序列帧')
                    if read_pixels(files[index]).shape != sample.shape:
                        raise BridgeError(
                            'SEQUENCE_FRAME_MISMATCH',
                            '序列尺寸不一致：%s 和首帧 %s 不是一个尺寸。'
                            '样本帧必须同尺寸，检查文件夹别混进别的图。'
                            % (files[index], files[sample_index]))
            if stop is not None:
                for index in dict.fromkeys(mapping):
                    _check_stop('等待序列帧')
                    if index != sample_index and read_pixels(files[index]).shape != sample.shape:
                        raise BridgeError('SEQUENCE_FRAME_MISMATCH', '序列尺寸不一致：%s' % files[index])
            break
        except BridgeError as exc:
            if stop is None or exc.code not in ('MISSING_FRAMES', 'SEQUENCE_FRAME_CORRUPT'):
                raise
            emit_progress('等待序列帧', 0, len(files), node_id, waiting=exc.message.split('，')[0])
            stop.wait(1.0)
    present = [i for i, index in enumerate(mapping)
               if index is not None and files[index] is not None]
    color = {}
    sample_file = files[sample_index]
    if sample_file and sample_file.suffix.lower() == '.exr':
        from exr_io import detect_color_space, parse_exr_header
        info = parse_exr_header(sample_file)
        detected, marked = detect_color_space(info)
        requested = lp.get('input_color_space', 'auto')
        color = dict(
            detected_color_space=detected, color_space_marked=marked,
            resolved_color_space=detected if requested == 'auto' else requested,
            exr_channels=[name for name, _ in (info or {}).get('channels', [])],
            exr_compression=(info or {}).get('compression', ''))
    return dict(sequence=True, single=single, stamp=sequence_stamp(files), count=len(files),
                **color,
                first=first, prefix=prefix, missing=files.count(None),
                sparse=bool(files.count(None)) and
                lp['missing_frames'] in ('sparse', 'fail'),
                present_frames=present, present_count=len(present),
                frame_count=len(mapping),
                raw_width=sample.shape[1], height=sample.shape[0], codec=next(f.suffix[1:] for f in files if f),
                input_depth=sample.dtype.itemsize * 8)


def checked_files(source):
    files, first, _ = scan(source['path'], source['single'])
    if (source['stamp'] != sequence_stamp(files) or first != source['first']
            or len(files) != source['count']):
        raise BridgeError('SOURCE_CHANGED', '图片序列已变化，请重新扫描素材。')
    return files
