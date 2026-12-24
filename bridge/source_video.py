"""原片按显示顺序取帧。查看器和推理分别持有解码器。"""
import os
import tempfile
import threading
import uuid
from pathlib import Path

import numpy as np
from common import BridgeError, _as_float, _as_bool, _as_int
from loader_nodes import map_frame_indices, parse_loader_params, process_channels
from source_sequence import EXTENSIONS, checked_files, probe_sequence, read_pixels, sequence_mapping
from task_control import _check_stop


def _probe_video(path, lp):
    import av
    try:
        with av.open(path) as container:
            stream = container.streams.video[0]
            rate = stream.average_rate or stream.guessed_rate or 25
            seconds = (float(stream.duration * stream.time_base) if stream.duration
                       else (container.duration or 0) / av.time_base)
            count = stream.frames or round(seconds * rate)
            if not count:
                raise BridgeError('VIDEO_UNREADABLE', '视频没有可用的帧数或时长。')
            return dict(fps=float(rate), raw_width=stream.width, height=stream.height, count=count,
                        frame_count=len(map_frame_indices(count, lp, timeline=True)),
                        estimated=not bool(stream.frames), codec=stream.codec_context.name,
                        input_depth=max((c.bits for c in stream.format.components), default=8) if stream.format else 8,
                        stamp=str(os.stat(path).st_mtime_ns))
    except (OSError, IndexError, ValueError) as exc:
        raise BridgeError('VIDEO_UNREADABLE', '无法打开原片：%s\n%s' % (path, exc)) from exc

def open_source(params, allow_wait=False):
    path = os.path.abspath(params['path'])
    lp = parse_loader_params(params)
    proxy = params.get('proxy', 'none')
    if proxy not in ('none', 'half', 'quarter'):
        raise BridgeError('PARAM_INVALID', '请选择原片、1/2 或 1/4 代理。')
    node_id = params.get('node_id', '')
    if os.path.isdir(path) or Path(path).suffix.lower() in EXTENSIONS:
        try:
            source = probe_sequence(path, lp, _as_bool(params, 'single_image', False, '仅导入单张'),
                                    allow_wait, node_id)
        except OSError as exc:
            raise BridgeError('FILE_NOT_FOUND', '无法读取图片序列：%s' % exc) from exc
        source['fps'] = _as_float(params, 'fps', 25, 0.1, 240, '序列帧率')
    else:
        source = _probe_video(path, lp)
    start = max(0, lp['global_in'])
    total = source['frame_count']
    source.update(path=path, id=uuid.uuid4().hex, loader=lp, proxy=proxy, origin=start,
                  width=max(1, round(source['raw_width'] * lp['pixel_aspect'])))
    effect = params.get('sources', {}).get('effect_mask')
    if effect or params.get('effect_files'):
        source['effect'] = effect or dict(files=params['effect_files'], origin=params.get('effect_origin', 0))
        source['invert_effect'] = _as_bool(params, 'invert_effect_mask', False, '反转效果蒙版')
        reader = Reader(source)
        try:
            reader.image(0)
        finally:
            reader.close()
    if source.get('resolved_color_space'):
        result_color = (
            'EXR 色彩：%s识别为 %s，当前按 %s 处理%s。' % (
                '文件标记' if source.get('color_space_marked') else '无标记默认',
                'linear（线性）' if source['detected_color_space'] == 'linear' else 'sRGB',
                'linear 转 sRGB' if source['resolved_color_space'] == 'linear' else 'sRGB 原样',
                '（手动选择）' if lp['input_color_space'] != 'auto' else ''))
    else:
        result_color = ''
    sparse = bool(source.get('sparse'))
    present = [start + i for i in source.get('present_frames', [])]
    entry = dict(source=source, frame_count=total, sparse=sparse,
                 present_frames=present)
    outputs = dict(node_id=node_id, frame_count=total, origin=start, fps=source['fps'],
                   image=entry,
                   alpha=dict(entry, source=dict(source, channel='alpha')))
    result = dict(frame_count=total, fps=source['fps'],
                  duration=total/source['fps'], outputs=outputs,
                  sparse=sparse, present_frames=present,
                  detected_color_space=source.get('detected_color_space'),
                  resolved_color_space=source.get('resolved_color_space'),
                  color_space_marked=source.get('color_space_marked'))
    if result_color:
        result['message'] = result_color
    if sparse:
        result['message'] = (result_color + ' ' if result_color else '') + (
            '稀疏序列：实际 %d 帧（第 %s 帧），共 %d 帧范围，'
            '中间缺帧是无样本，没有用黑帧补。接到样本训练的 '
            'Ground Truth 会自动按这些帧号标记样本，直接点'
            '开始训练。' % (len(present),
                            '、'.join(map(str, present[:12])), total))
    return result


class Reader:
    def __init__(self, source):
        self.source = source
        self.container = self.mask_reader = None
        self.files = None
        self.factor = {'half': 2, 'quarter': 4}.get(source.get('proxy'), 1)
        self.effect = source.get('effect')
        if self.effect and 'files' not in self.effect:
            self.mask_reader = Reader(self.effect)
        path = source['path']
        lp = parse_loader_params(source['loader'])
        if source.get('sequence'):
            self.files = checked_files(source)
            self.mapping = sequence_mapping(self.files, source['first'], lp)
            self.rate = source['fps']
            return
        import av
        if str(os.stat(path).st_mtime_ns) != source['stamp']:
            raise BridgeError('SOURCE_CHANGED', '原片已更改，请重新导入。')
        self.mapping = map_frame_indices(source['count'], lp, timeline='origin' in source)
        self.container = av.open(path)
        self.stream = self.container.streams.video[0]
        self.frames = self.container.decode(self.stream)
        self.index = -1
        self.last = None
        self.rate = self.stream.average_rate or self.stream.guessed_rate
        self.regular = self.rate and self.rate == self.stream.base_rate

    def close(self):
        if self.container:
            self.container.close()
        if self.mask_reader:
            self.mask_reader.close()

    def _decode(self, target):
        if target == self.index:
            return self.last
        if target < self.index or target > self.index + 12:
            start = self.stream.start_time or 0
            if self.regular:
                step = 1 / (self.rate * self.stream.time_base)
                try:
                    self.container.seek(start + int(target * step), stream=self.stream)
                    self.frames = self.container.decode(self.stream)
                    for frame in self.frames:
                        if frame.pts is None:
                            break
                        position = round((frame.pts - start) / step)
                        if position == target:
                            self.index, self.last = position, frame
                            return frame
                        if position > target:
                            break
                except (OSError, ValueError):
                    pass
            if target < self.index or self.regular:
                self.container.seek(start, stream=self.stream)
                self.frames = self.container.decode(self.stream)
                self.index = -1
        while self.index < target:
            self.last = next(self.frames)
            self.index += 1
        return self.last

    def _mask(self, number):
        from PIL import Image
        if not self.effect:
            return None
        files = self.effect.get('files', [])
        count = len(self.mask_reader.mapping) if self.mask_reader else len(files)
        index = self.source['origin'] + number - self.effect.get('origin', 0)
        if count == 1:
            index = 0
        if not 0 <= index < count:
            return 0.0
        size = self.source['width'], self.source['height']
        if self.mask_reader:
            rgba = self.mask_reader.pixels(index)
            values = rgba.astype(np.float32, copy=False)
            if rgba.dtype.kind == 'u':
                values = values / np.iinfo(rgba.dtype).max
            values = (values[..., 3] if self.effect.get('channel') == 'alpha' else
                      values[..., :3] @ np.array([0.299, 0.587, 0.114], np.float32)).clip(0, 1)
        else:
            try:
                with Image.open(files[index]) as image:
                    values = np.asarray(image.convert('L'), np.float32) / 255
            except OSError as exc:
                raise BridgeError('FILE_NOT_FOUND', '效果蒙版无法读取，请重新运行上游节点：%s' % files[index]) from exc
        if values.shape[::-1] != size:
            raise BridgeError('MASK_VIDEO_SIZE_MISMATCH', '效果蒙版尺寸 %s 与素材 %s 不一致。' % (values.shape[::-1], size))
        return 1 - values if self.source['invert_effect'] else values

    def pixels(self, number):
        """Loader 工作精度。浮点素材在查看器或模型适配时才限幅。"""
        if not 0 <= number < len(self.mapping):
            raise BridgeError('PARAM_INVALID', '帧号超出素材范围：%d' % number)
        target = self.mapping[number]
        if target is None and self.source.get('sparse'):
            raise BridgeError(
                'MISSING_FRAMES',
                '第 %d 帧没有样本/素材（稀疏序列缺帧）：实际只有'
                '第 %s 帧。拨到有帧的位置看，或把这帧补进文件夹'
                '重新导入。' % (
                    self.source.get('origin', 0) + number,
                    '、'.join(str(self.source.get('origin', 0) + i)
                              for i in self.source.get(
                                  'present_frames', [])[:12])))
        lp = self.source['loader']
        depth = lp['depth']
        width = self.source.get('raw_width') or self.stream.width
        height = self.source['height']
        if target is None:
            raw = np.zeros((height, width, 4), np.uint8)
        elif self.files:
            raw = read_pixels(self.files[target])
            if raw.shape[:2] != (height, width):
                raise BridgeError('SEQUENCE_FRAME_MISMATCH', '序列尺寸不一致：%s' % self.files[target])
        else:
            frame = self._video_frame(target)
            raw = frame.to_ndarray(format='rgba' if depth == 8 else 'rgba64le')
        rgba = raw.astype(np.float32)
        if raw.dtype.kind == 'u':
            rgba /= np.iinfo(raw.dtype).max
        if self.source['width'] != width:
            import cv2
            rgba = cv2.resize(rgba, (self.source['width'], height), interpolation=cv2.INTER_LANCZOS4)
        rgb, alpha = process_channels(
            rgba, lp, self._mask(number),
            input_space=self.source.get('resolved_color_space'))
        rgba = np.dstack((rgb, alpha)).astype(np.float32, copy=False)
        if depth == 32:
            return rgba
        limit = (1 << depth) - 1
        return np.rint(rgba.clip(0, 1) * limit).astype(np.uint16 if depth == 16 else np.uint8)

    def image(self, number, proxy=False):
        from PIL import Image
        if not 0 <= number < len(self.mapping):
            raise BridgeError('PARAM_INVALID', '帧号超出素材范围：%d' % number)
        lp = self.source['loader']
        if (not self.files and self.mapping[number] is not None and not self.effect
                and lp['depth'] == 8 and lp['pixel_aspect'] == 1 and not any(lp[k] for k in
                    ('make_alpha_solid', 'post_multiply', 'remove_curve', 'invert_alpha'))):
            frame = self._video_frame(self.mapping[number])
            image = (Image.fromarray(frame.to_ndarray(format='rgba'))
                     if any(c.is_alpha for c in frame.format.components) else frame.to_image())
        else:
            pixels = self.pixels(number)
            if pixels.dtype == np.uint16:
                pixels = ((pixels.astype(np.uint32) + 128) // 257).astype(np.uint8)
            elif pixels.dtype.kind == 'f':
                pixels = np.rint(pixels.clip(0, 1) * 255).astype(np.uint8)
            image = Image.fromarray(pixels)
        if self.source.get('channel') == 'alpha':
            image = image.convert('RGBA').getchannel('A')
        if proxy and self.factor > 1:
            image = image.reduce(self.factor)
        return image

    def _video_frame(self, target):
        try:
            return self._decode(target)
        except (StopIteration, OSError, ValueError) as exc:
            raise BridgeError('VIDEO_UNREADABLE', '原片第 %d 帧读取失败：%s' % (target, exc)) from exc


_lock = threading.Lock()
_reader = None
_scratch = None


def source_frame(params):
    global _reader, _scratch
    with _lock:
        source = params['source']
        if _reader is None or _reader.source != source:
            if _reader:
                _reader.close()
                _reader = None
            _reader = Reader(source)
        if _scratch is None:
            _scratch = tempfile.TemporaryDirectory(prefix='mattebox-preview-')
        image = _reader.image(params['frame'], proxy=True)
        if _reader.factor > 1:
            image = image.resize((source['width'], source['height']))
        path = Path(_scratch.name) / ('frame.png' if image.mode == 'RGBA' else 'frame.bmp')
        image.save(path, compress_level=1)
        return {'preview': str(path)}


def materialize_source_frame(params):
    """loaderFrame 单帧预览：把导入节点某一帧解码成文件给下游单帧算。

    params={source, frame（相对 source origin 的下标）, out_dir,
    node_id}。image/alpha 两路都写（alpha 用 channel='alpha' 的
    source 副本），outputs 形状和其它节点一致，下游按
    pattern + origin + timeline 切单帧。proxy 时先按代理解码再
    放大回原尺寸（同 source_frame 查看器口径），下游拿到的
    永远是原尺寸单帧。Reader 用完即关，不占查看器解码器。"""
    source = params.get('source')
    if not isinstance(source, dict) or not source:
        raise BridgeError(
            'PARAM_INVALID',
            '单帧预览没给导入素材（source）：先在导入节点选好素材'
            '再看单帧。')
    if 'frame' not in params:
        raise BridgeError(
            'PARAM_INVALID',
            '单帧预览没给帧号（frame）：界面会按当前帧发，手动调用'
            '请传相对素材起点的帧下标。')
    frame = _as_int(params, 'frame', 0, 0, 10 ** 9, '预览帧')
    out_dir = params.get('out_dir') or ''
    if not isinstance(out_dir, str) or not out_dir:
        raise BridgeError(
            'PARAM_INVALID',
            '单帧预览没给预览缓存目录（out_dir）：界面会分配独立'
            '目录，手动调用请传 out_dir。')
    node_id = params.get('node_id', '')
    if not isinstance(node_id, str):
        raise BridgeError('PARAM_INVALID', '节点编号（node_id）必须是文字。')
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as exc:
        raise BridgeError(
            'PARAM_INVALID',
            '单帧预览缓存目录建不出来：%s\n%s\n换一个能写的文件夹再试。'
            % (out_dir, exc))
    if not os.path.isdir(out_dir):
        raise BridgeError(
            'PARAM_INVALID',
            '单帧预览缓存目录不是文件夹：%s\n换一个文件夹再试。' % out_dir)
    readers = []
    try:
        images = {}
        for route, route_source in (
                ('image', source),
                ('alpha', dict(source, channel='alpha'))):
            reader = Reader(route_source)
            readers.append(reader)
            image = reader.image(frame, proxy=True)
            if reader.factor > 1:
                image = image.resize(
                    (route_source['width'], route_source['height']))
            images[route] = image
        files = {}
        for route, name in (('image', 'frame_0000.png'),
                            ('alpha', 'alpha_0000.png')):
            path = os.path.join(out_dir, name)
            images[route].save(path, compress_level=1)
            files[route] = path
    finally:
        for reader in readers:
            reader.close()
    try:
        origin = int(source.get('origin') or 0)
    except (TypeError, ValueError):
        origin = 0
    return {'outputs': {
        'node_id': node_id, 'out_dir': out_dir,
        'frame_count': 1, 'origin': origin + frame,
        # source 带回：下游清洁板 Hold 单帧预览要按源取定格帧。
        'image': {'dir': out_dir, 'pattern': 'frame_%04d.png',
                  'files': [files['image']], 'frame_count': 1,
                  'source': source},
        'alpha': {'dir': out_dir, 'pattern': 'alpha_%04d.png',
                  'files': [files['alpha']], 'frame_count': 1}}}


def _protect_originals(params, sources):
    """导出器只看得到临时 PNG，清理同名旧帧前还需核对原片。"""
    from export_validation import _validate_export_params
    from exporters import _check_no_output_overlap
    fmt, directory, prefix, *_ = _validate_export_params(params)
    originals = set()
    for source in sources.values():
        while source:
            if 'files' in source:
                originals.update(source['files'])
            elif source.get('sequence'):
                originals.update(f for f in checked_files(source) if f)
            else:
                originals.add(source['path'])
            source = source.get('effect')
    patterns, names = [], []
    if fmt == 'png_sequence':
        for route in ('fg', 'alpha'):
            if params.get('export_' + route, True):
                patterns.append(os.path.join(directory, prefix + '_' + route + '_%04d.png'))
    elif fmt == 'exr_sequence':
        patterns.append(os.path.join(directory, prefix + '_%04d.exr'))
    elif fmt == 'prores4444':
        names.append(prefix + '_prores4444.mov')
    if fmt == 'mp4_preview' or params.get('preview_mp4'):
        names.append(prefix + '_preview.mp4')
    try:
        _check_no_output_overlap(originals, directory, names, patterns)
    except ValueError as exc:
        raise BridgeError('EXPORT_OVERLAP', str(exc)) from exc


def run_with_sources(method, fn, params):
    """按下游接口取原片。仅要求序列文件的旧节点在运行时生成输入。"""
    if method == 'loaderNode':
        return fn(params)
    sources = params.pop('sources', {})
    primary = sources.get('image') or sources.get('background') or sources.get('fg') or sources.get('alpha') or {}
    origin = params.pop('input_origin', primary.get('origin', 0))
    count = params.pop('input_count', 0)
    if not sources:
        return fn(params)
    if method == 'export':
        _protect_originals(params, sources)
        # 两路直读时只解码选区，临时序列从零编号，导出器不再二次裁剪。
        if 'fg' in sources and 'alpha' in sources and count:
            first = params.get('in_frame', 0)
            last = params.get('out_frame', -1)
            if last < 0:
                last = count - 1
            if 0 <= first <= last < count:
                origin += first
                count = last - first + 1
                params.update(in_frame=0, out_frame=count - 1)
    source = sources.get('image')
    if source and method == 'sam2Track':
        return fn(dict(params, video_source=source))
    if source and method in ('rotoBrush', 'rotoBrushPreview', 'rotoBrushFreeze'):
        return fn(dict(params, video_source=source))
    with tempfile.TemporaryDirectory(prefix='mattebox-input-') as temp:
        for port, src in sources.items():
            if port not in ('image', 'background', 'foreground', 'effect_mask', 'match_reference', 'fg', 'alpha', 'mask', 'strength', 'ground_truth', 'preview'):
                raise BridgeError('PARAM_INVALID', '此输入口不支持视频：' + port)
            if port == 'image' and method == 'matanyone2Matte':
                continue
            reader = Reader(src)
            try:
                offset = origin - src.get('origin', 0)
                if method in ('vitmatteRefine', 'matanyone2Matte'):
                    index = params['source_frame'] if method == 'vitmatteRefine' else params['start_frame']
                    path = (Path(params['out_dir']) / 'refined' / ('source_%04d.png' % index)
                            if port == 'image' else Path(temp) / 'mask.png')
                    path.parent.mkdir(parents=True, exist_ok=True)
                    local = 0 if port == 'mask' and len(reader.mapping) == 1 else index + offset
                    reader.image(local).save(path, compress_level=1)
                    params[port] = str(path)
                    continue
                folder = Path(temp) / port
                if method == 'applyRefined' and port == 'image':
                    folder = Path(params['out_dir']) / 'refined' / ('source-' + uuid.uuid4().hex)
                folder.mkdir(parents=True)
                pattern = str(folder / 'frame_%04d.png')
                for i in range(count or len(reader.mapping)):
                    _check_stop('准备原片')
                    local = i + offset
                    if (method == 'copycatTrain' and src.get('sparse')
                            and 0 <= local < len(reader.mapping)
                            and reader.mapping[local] is None):
                        # 稀疏样本缺帧不物化：不写黑帧冒充样本，
                        # 训练桥按 present_frames 帧号对齐取样。
                        continue
                    if port in ('effect_mask', 'strength') and len(reader.mapping) == 1:
                        local = 0
                    if 0 <= local < len(reader.mapping):
                        image = reader.image(local)
                    elif port in ('foreground', 'effect_mask'):
                        from PIL import Image
                        image = Image.new('RGBA' if port == 'foreground' else 'L', (src['width'], src['height']))
                    else:
                        raise BridgeError('PARAM_INVALID', '全局第 %d 帧缺少输入，请检查两路素材的起止范围。' % (origin + i))
                    image.save(pattern % i, compress_level=1)
                    if method == 'applyRefined':
                        # 临时解码时间不能被误认为重新抠像，导致本次精修被丢弃。
                        original = reader.files[reader.mapping[local]] if reader.files and reader.mapping[local] is not None else src['path']
                        stamp = os.stat(original).st_mtime_ns
                        os.utime(pattern % i, ns=(stamp, stamp))
                key = {'image': {'applyRefined': 'fg', 'corridorKeyMatte': 'image'}.get(method, 'input'),
                       'mask': 'alpha' if method == 'applyRefined' else 'mask',
                       'match_reference': 'reference'}.get(port, port)
                params[key + '_pattern'] = pattern
                # 这里已经把每一路解码成以主输入 global origin 为 0
                # 的临时序列；后面的时间线切片必须使用临时序列的起点，
                # 不能继续拿原始 source 的 origin，否则效果蒙版/前景
                # 会被二次错位切片。
                origins = params.setdefault('input_origins', {})
                if isinstance(origins, dict):
                    origins[key] = origin
            finally:
                reader.close()
        if source and method == 'matanyone2Matte':
            reader = Reader(source)
            try:
                if (params.get('start_frame', 0) == 0 and params.get('end_frame', -1) in (-1, source['count'] - 1)
                        and not source.get('effect') and source['loader'] == parse_loader_params({})
                        and source['path'].lower().endswith(('.mp4', '.mov', '.avi'))):
                    return fn(dict(params, video=source['path'], fps=source['fps'], end_frame=-1))
                return _matte_range(fn, params, reader, Path(temp) / 'input.avi')
            finally:
                reader.close()
        result = fn(params)
        if method == 'applyRefined' and source:
            result.setdefault('fg_pattern', params['fg_pattern'])
        if source and method == 'vitmatteRefine':
            result['source_file'] = params['image']
        return result


def _matte_range(fn, params, reader, path):
    import av
    from fractions import Fraction
    with av.open(str(path), 'w') as container:
        video = container.add_stream('ffv1', rate=Fraction(reader.rate or 25).limit_denominator(100000))
        video.width, video.height = reader.source['width'], reader.source['height']
        video.pix_fmt = 'bgr0'
        for i in range(params['start_frame'], params['end_frame'] + 1):
            _check_stop('读取抠像范围')
            frame = av.VideoFrame.from_image(reader.image(i).convert('RGB'))
            container.mux(video.encode(frame))
        container.mux(video.encode())
    return fn(dict(params, video=str(path), start_frame=0, end_frame=-1, fps=reader.source['fps']))
