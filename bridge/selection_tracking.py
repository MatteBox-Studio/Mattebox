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
    return old if _identity(params) and old.get('source') == _identity(params) else {}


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
    for prompt in prompts:
        if (not prompt.get('box') and not any(prompt.get('labels', [1]))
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
                               pending=sorted(pending))
    if stopped:
        _set_partial(outputs=outputs)
        raise stopped
    result.update(outputs=outputs, masks=files, frames=len(available))
    return result
