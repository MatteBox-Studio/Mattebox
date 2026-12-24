"""节点粗选的局部跟踪。每次生成独立版本，未覆盖帧沿用上一版。"""
import os
import shutil
import tempfile
from pathlib import Path

from common import BridgeError, _as_int
from node_outputs import build_outputs
from task_control import _set_partial


def _mask(directory, index, obj=None):
    base = Path(directory)
    if obj is not None:
        base = base / 'objects' / str(obj)
    return base / ('mask_%04d.png' % index)


def _identity(params):
    return (params.get('video_source') or {}).get('id') or params.get('frame_dir')


def _previous(params):
    old = params.get('previous_track') or {}
    if not _identity(params) or old.get('source') != _identity(params):
        return {}
    settings = old.get('settings', {})
    if settings.get('model', 'sam2.1_hiera_base_plus') != params.get('model', 'sam2.1_hiera_base_plus'):
        return {}
    if settings.get('text_confidence', .5) != _settings(params).get('text_confidence', .5):
        return {}
    return old


def _settings(params):
    settings = {key: params.get(key, default) for key, default in (
        ('model', 'sam2.1_hiera_base_plus'), ('threshold', 0.0),
        ('fill_hole', True), ('non_overlap_masks', False))}
    if settings['model'] in ('sam3', 'sam3.1'):
        settings['text_confidence'] = params.get('text_confidence', .5)
    return settings


def _additions(params, old, preview):
    """只识别在已跟踪选区上追加的正点。移点、删点、减选和改框仍交给完整预测。"""
    if not old or ('settings' in old and old['settings'] != _settings(params)):
        return None
    before = {(p['frame'], p['obj_id']): p for p in old.get('prompts', [])
              if not preview or p['frame'] == params['frame_idx']}
    added = {}
    for p in params['prompts']:
        key = p['frame'], p['obj_id']
        prev = before.pop(key, {})
        pts, prior = p.get('points') or [], prev.get('points') or []
        labels = p.get('labels') or [1] * len(pts)
        n = len(prior)
        if (key[1] not in old['objects'] or p.get('text') != prev.get('text')
                or (p.get('box') or []) != (prev.get('box') or [])
                or pts[:n] != prior or labels[:n] != (prev.get('labels') or [1] * n)
                or not all(labels[n:])):
            return None
        if pts[n:]:
            added[key] = dict(add_points=pts[n:])
    if before:
        return None
    if added:
        return added
    # 单步或中断后续跟同一批补点时，从当初增选前的遮罩恢复细节。
    return {(p['frame'], p['obj_id']): dict(add_points=p['add_points'], path=p['path'])
            for p in old.get('additions', []) if os.path.isfile(p['path'])
            and (not preview or p['frame'] == params['frame_idx'])} or None


def seeds(params, start=None):
    old = _previous(params)
    prompts = params['prompts']
    keys = {(p['frame'], p['obj_id']) for p in prompts}
    if start is not None:
        keys.update((start, p['obj_id']) for p in prompts)
    result = []
    known = set(old.get('frames', []))
    objects = old.get('objects', [])
    for frame, obj in sorted(keys):
        if frame not in known or obj not in objects:
            continue
        path = _mask(old['dir'], frame, obj if len(objects) > 1 else None)
        if path.is_file():
            result.append(dict(frame=frame, obj_id=obj, path=str(path)))
    seeded = {(p['frame'], p['obj_id']) for p in result}
    additions = _additions(params, old, start is None)
    if additions is not None and set(additions) <= seeded:
        for seed in result:
            key = seed['frame'], seed['obj_id']
            seed.update(additions.get(key, dict(add_points=[])))
    for prompt in prompts:
        if (not prompt.get('text') and not prompt.get('box') and not any(prompt.get('labels', [1]))
                and (prompt['frame'], prompt['obj_id']) not in seeded):
            raise BridgeError('PARAM_INVALID', '第 %d 帧没有可减选的目标，请先加前景点或框选。'
                              % prompt['frame'])
    return result


def _reuse(src, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        dest.unlink()
    try:
        os.link(src, dest)
    except OSError:
        shutil.copyfile(src, dest)


def base_track(params, seed_masks):
    if not any('add_points' in seed for seed in seed_masks):
        return None
    old = _previous(params)
    edited = sorted({seed['obj_id'] for seed in seed_masks if seed.get('add_points')})
    return dict(dir=old['dir'], frames=old['frames'], objects=old['objects'], edited=edited)


def track(params, count, run):
    start = _as_int(params, 'track_start', 0, 0, count - 1, '跟踪起点')
    direction = params.get('track_direction') or 'both'
    step = params.get('track_step', False)
    lo = start if direction == 'forward' else max(0, start - 1) if step else 0
    hi = start if direction == 'backward' else min(count - 1, start + 1) if step else count - 1
    # 时间线入/出点：只在范围内跟踪，别整段素材都跑（CC 2026-12-16）。
    # start_frame/end_frame 是相对输入帧列表的下标，和素材帧号同口径。
    window_lo = _as_int(params, 'start_frame', 0, 0, count - 1, '入点帧')
    window_hi = _as_int(params, 'end_frame', count - 1, 0, count - 1, '出点帧')
    if window_hi < window_lo:
        raise BridgeError(
            'PARAM_INVALID',
            '时间线入点/出点没有交集：入点第 %d 帧、出点第 %d 帧。'
            '把入点/出点调到素材范围内再跟踪。' % (window_lo, window_hi))
    if not window_lo <= start <= window_hi:
        raise BridgeError(
            'PARAM_INVALID',
            '打点帧（第 %d 帧）不在时间线入点/出点范围（第 %d–%d 帧）内：'
            '把播放头移到范围内再打点/跟踪，或调整入点、出点。'
            % (start, window_lo, window_hi))
    prompts = params['prompts']
    if not step:
        # 整段/单向重跑的起点必须是打点帧：播放头停在无提示帧时
        # SAM3.1 从该帧传播会报 No existing output。自动吸附到
        # 窗口内最近的打点帧，SAM2.1/SAM3.1 行为一致；±1 步进
        # 是靠旧结果种子逐帧走的，起点保持播放头不动。
        prompt_frames = sorted({p['frame'] for p in prompts
                                if window_lo <= p['frame'] <= window_hi})
        if not prompt_frames:
            raise BridgeError(
                'PARAM_INVALID',
                '入点/出点范围内没有打点帧（第 %d–%d 帧）：把播放头'
                '移到打点帧，或调整入点、出点再跟踪。'
                % (window_lo, window_hi))
        if start not in prompt_frames:
            start = min(prompt_frames, key=lambda f: (abs(f - start), f))
            lo = start if direction == 'forward' else window_lo
            hi = start if direction == 'backward' else window_hi
    lo = max(lo, window_lo)
    hi = min(hi, window_hi)
    old = _previous(params)
    objects = sorted({p['obj_id'] for p in prompts})
    seed_masks = seeds(params, start)
    if not any(p['frame'] == start for p in prompts + seed_masks):
        raise BridgeError('PARAM_INVALID', '第 %d 帧还没有选区，请先打点或回到参考帧。' % start)
    root = Path(params['out_dir'])
    root.mkdir(parents=True, exist_ok=True)
    folder = tempfile.mkdtemp(prefix='track-', dir=root)
    # 传给 SAM2 的条件提示也限制在时间线窗口内，范围外保存的旧提示不
    # 参与本次推理；打点起始帧已在上面验证必须位于窗口内。
    window_prompts = [p for p in prompts
                      if window_lo <= p['frame'] <= window_hi]
    window_seeds = [p for p in seed_masks
                    if window_lo <= p['frame'] <= window_hi]
    payload = dict(params, out_dir=folder, track_bounds=[lo, hi],
                   track_start=start, frame_idx=start,
                   prompts=window_prompts, seed_masks=window_seeds)
    payload.pop('previous_track', None)
    payload['base_track'] = base_track(params, seed_masks)
    if payload['base_track']:
        # 只有每一帧都有旧版时才可只传播新增部分。缺帧时仍需生成完整目标。
        payload['base_track']['detail_only'] = set(range(lo, hi + 1)) <= set(old['frames'])
        if payload['base_track']['detail_only']:
            # detail_only 只贴补点帧作条件帧：传播起点必须落在补点帧，
            # 否则从原打点帧传播会报 No existing output（2026-12-20
            # 27 帧打点跑通、0 帧补点再跑全帧实测）。区间不变。
            added = sorted({s['frame'] for s in window_seeds
                            if s.get('add_points')})
            if added and start not in added:
                start = min(added, key=lambda f: (abs(f - start), f))
                payload['track_start'] = start
                payload['frame_idx'] = start
    stopped = None
    try:
        result = run(payload, range(lo, hi + 1))
    except BridgeError as exc:
        if exc.code != 'TASK_STOPPED':
            raise
        stopped = exc
        result = {}
    # runner 先写各对象，最后原子发布合并图。停止时只认已发布的帧。
    done = {f for f in range(lo, hi + 1) if _mask(folder, f).is_file()}
    if not done and stopped:
        raise stopped
    if not stopped and len(done) != hi - lo + 1:
        raise BridgeError('RUNNER_FAILED', '跟踪区间缺帧，请重新跟踪。')
    available = set(done)
    if old.get('objects') == objects:
        for f in set(old['frames']) - done:
            if not 0 <= f < count:
                continue
            parts = objects + [None] if len(objects) > 1 else [None]
            if all(_mask(old['dir'], f, obj).is_file() for obj in parts):
                for obj in parts:
                    _reuse(_mask(old['dir'], f, obj), _mask(folder, f, obj))
                available.add(f)
    # 中断重跟时，区间内还没覆盖的旧版帧仅供对照，续跑补齐后才能交给下游。
    pending = set(old.get('pending', [])) & available
    if stopped:
        pending.update(available.intersection(range(lo, hi + 1)))
    pending.difference_update(done)
    # 完整性只看时间线入/出点这一段（lo/hi 是这次传播走的区间，
    # 断点续跟时会比窗口小）：范围外的旧帧不参与发布，也不挡完整。
    window = range(window_lo, window_hi + 1)
    window_pending = pending.intersection(window)
    complete = all(f in available for f in window) \
        and not window_pending and not stopped
    files = []
    publish_dir = folder
    if complete:
        # 发布给下游的 mask 从 0 重新编号：输出 origin 记的是这一段
        # 第一帧的全局帧号，下游按“全局帧 - origin”取下标，和抠像/
        # 调色/合成节点一套口径。内部跟踪目录仍按绝对帧号存（断点
        # 续跟/补点都靠它），这里硬链接一份发布用，不改内部文件。
        publish_dir = os.path.join(folder, 'publish')
        os.makedirs(publish_dir, exist_ok=True)
        for offset, f in enumerate(window):
            path = _mask(publish_dir, offset)
            _reuse(_mask(folder, f), path)
            files.append(str(path))
    outputs = build_outputs(params['node_id'], publish_dir, {'mask': files})
    outputs['frame_count'] = len(files)
    outputs['tracking'] = dict(dir=folder, frames=sorted(available), objects=objects,
                                source=_identity(params), prompts=prompts, stopped=bool(stopped),
                               pending=sorted(pending), settings=_settings(params),
                                additions=[s for s in window_seeds
                                           if s.get('add_points')])
    if stopped:
        _set_partial(outputs=outputs)
        raise stopped
    # 旧版本自动清理：新版完整发布后，删掉上一版 track 目录
    # （只删本节点 out_dir 下的 track-*，冻结/引用中的不碰：
    # additions 引用旧目录时保留）。
    if complete and old.get('dir') and old['dir'] != folder:
        old_dir = Path(old['dir'])
        additions = outputs['tracking'].get('additions') or []
        referenced = any(str(old_dir) in str(a.get('path', ''))
                         for a in additions)
        if (not referenced and old_dir.parent == root
                and old_dir.name.startswith('track-')
                and old_dir.is_dir()):
            shutil.rmtree(old_dir, ignore_errors=True)
    result.update(outputs=outputs, masks=files, frames=len(available))
    return result
