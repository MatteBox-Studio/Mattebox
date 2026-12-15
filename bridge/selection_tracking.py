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
    prompts = params['prompts']
    old = _previous(params)
    objects = sorted({p['obj_id'] for p in prompts})
    seed_masks = seeds(params, start)
    if not any(p['frame'] == start for p in prompts + seed_masks):
        raise BridgeError('PARAM_INVALID', '第 %d 帧还没有选区，请先打点或回到参考帧。' % start)
    root = Path(params['out_dir'])
    root.mkdir(parents=True, exist_ok=True)
    folder = tempfile.mkdtemp(prefix='track-', dir=root)
    payload = dict(params, out_dir=folder, track_bounds=[lo, hi], seed_masks=seed_masks)
    payload.pop('previous_track', None)
    payload['base_track'] = base_track(params, seed_masks)
    if payload['base_track']:
        # 只有每一帧都有旧版时才可只传播新增部分。缺帧时仍需生成完整目标。
        payload['base_track']['detail_only'] = set(range(lo, hi + 1)) <= set(old['frames'])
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
    complete = len(available) == count and not pending and not stopped
    files = [str(_mask(folder, f)) for f in range(count)] if complete else []
    outputs = build_outputs(params['node_id'], folder, {'mask': files})
    outputs['frame_count'] = count
    outputs['tracking'] = dict(dir=folder, frames=sorted(available), objects=objects,
                               source=_identity(params), prompts=prompts, stopped=bool(stopped),
                               pending=sorted(pending), settings=_settings(params),
                               additions=[s for s in seed_masks if s.get('add_points')])
    if stopped:
        _set_partial(outputs=outputs)
        raise stopped
    result.update(outputs=outputs, masks=files, frames=len(available))
    return result
