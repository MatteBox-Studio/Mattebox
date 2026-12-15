"""已跟踪帧的增选。保留原片分辨率的细节，预览和重跟共用。"""
from pathlib import Path

import cv2
import numpy as np
from PIL import Image


def read_mask(path, size):
    with Image.open(path) as image:
        if image.size != size:
            image = image.resize(size, Image.NEAREST)
        return np.asarray(image.convert('L')) > 0


def _component(mask, x, y):
    if not mask[y, x]:
        return None
    _, regions = cv2.connectedComponents(mask.astype(np.uint8))
    return regions == regions[y, x]


def _local_detail(model, image, mask, point, threshold):
    """细带在整帧缩放时容易消失。局部放大，只取含点击位置且未被裁边的增量。"""
    x, y = map(int, point)
    h, w = mask.shape
    radius = model.image_size // 16
    if not hasattr(model, 'crop_scores'):
        if type(model).__module__.startswith('efficient_track_anything.'):
            from efficient_track_anything.efficienttam_image_predictor import EfficientTAMImagePredictor as ImagePredictor
        else:
            from sam2.sam2_image_predictor import SAM2ImagePredictor as ImagePredictor
        predictor = ImagePredictor(model)
    for r in (radius, 2 * radius):
        left, top = max(0, x - r), max(0, y - r)
        right, bottom = min(w, x + r), min(h, y + r)
        crop = np.s_[top:bottom, left:right]
        patch = image.crop((left, top, right, bottom))
        click = np.array([[x - left, y - top]])
        if hasattr(model, 'crop_scores'):
            scores, quality = [model.crop_scores(patch, click, [1])], np.ones(1)
        else:
            predictor.set_image(np.array(patch))
            scores, quality, _ = predictor.predict(point_coords=click, point_labels=np.ones(1),
                                                    multimask_output=True, return_logits=True)
        for idx in np.argsort(-quality):
            part = _component((scores[idx] > threshold) & ~mask[crop], *click[0])
            if part is None:
                continue
            if ((left and part[:, 0].any()) or (top and part[0].any())
                    or (right < w and part[:, -1].any()) or (bottom < h and part[-1].any())):
                continue
            mask[crop] |= part
            return True
    return False


def source_image(frames, frame):
    if hasattr(frames, 'reader'):
        return frames.reader.image(frame).convert('RGB')
    with Image.open(Path(frames) / ('%d.jpg' % frame)) as source:
        return source.convert('RGB')


def add_detail(model, state, frames, seed, mask, threshold):
    frame, obj = seed['frame'], seed['obj_id']
    image = None
    for point in seed['add_points']:
        x, y = map(int, point)
        if mask[y, x]:
            continue
        if image is None:
            image = source_image(frames, frame)
        if _local_detail(model, image, mask, point, threshold):
            continue
        # 大目标可能跨过局部窗口，回到整帧，仍只接纳点中的新增连通域。
        model.add_new_mask(state, frame, obj, mask)
        _, ids, logits = model.add_new_points_or_box(
            state, frame, obj, points=np.asarray([point], np.float32), labels=np.ones(1, np.int32))
        proposal = (logits[ids.index(obj), 0] > threshold).cpu().numpy()
        part = _component(proposal & ~mask, x, y)
        if part is None:
            raise ValueError('第 %d 帧补点没有选中新增区域，请在细节内部换个位置打点。' % frame)
        mask |= part


class DetailWindow:
    """细小补选在整帧缩小后可能只剩几个特征点，改在局部窗口内传播。"""
    def __init__(self, shape, side, start, center):
        self.shape = shape
        self.side = side
        self.start = start
        self.initial = self.current = self._bounds(*center)

    def _bounds(self, x, y):
        h, w = self.shape
        left = min(max(x - self.side // 2, 0), w - self.side)
        top = min(max(y - self.side // 2, 0), h - self.side)
        return left, top, left + self.side, top + self.side

    def box(self, frame):
        return self.initial if frame == self.start else self.current

    def restore(self, frame, part):
        left, top, right, bottom = self.box(frame)
        full = np.zeros(self.shape, bool)
        full[top:bottom, left:right] = part
        if frame == self.start:
            # 双向传播的第二趟重新从补点帧出发。
            self.current = self.initial
        elif part.any():
            x, y, w, h = cv2.boundingRect(part.astype(np.uint8))
            cx, cy = x + w // 2, y + h // 2
            if max(abs(cx - self.side // 2), abs(cy - self.side // 2)) > self.side // 4:
                self.current = self._bounds(left + cx, top + cy)
        return full


def detail_window(seeds, exact, start, image_size):
    # 只在单一补选帧、单一目标且窗口能容纳全部补选时放大。
    if len(exact) != 1:
        return None
    (frame, obj), mask = next(iter(exact.items()))
    if frame != start:
        return None
    seed = next(s for s in seeds if (s['frame'], s['obj_id']) == (frame, obj))
    added = mask & ~read_mask(seed['path'], mask.shape[::-1])
    x, y, w, h = cv2.boundingRect(added.astype(np.uint8))
    # 窗口在细节两侧各留至少一个目标宽度，最小按局部分割半径的三倍取景。
    side = min(3 * max(image_size // 16, w, h), image_size // 4, *mask.shape)
    if not w or max(w, h) > side // 3 or max(mask.shape) <= side:
        return None
    window = DetailWindow(mask.shape, side, start, (x + w // 2, y + h // 2))
    left, top, right, bottom = window.initial
    return window, obj, added[top:bottom, left:right]


def _bridge_gap(frames, frame, box, neighbors):
    """相邻两帧分别按原片光流映射到缺失帧，只取两侧都支持的部分。"""
    left, top, right, bottom = box
    region = np.s_[top:bottom, left:right]

    def gray(i):
        return np.asarray(source_image(frames, i).crop(box).convert('L'))

    target = gray(frame)
    y, x = np.indices(target.shape, dtype=np.float32)
    supported = np.ones(target.shape, bool)
    for index, mask in neighbors:
        flow = cv2.calcOpticalFlowFarneback(target, gray(index), None, .5, 3, 17, 4, 5, 1.2, 0)
        projected = cv2.remap(mask[region].astype(np.float32), x + flow[..., 0],
                              y + flow[..., 1], cv2.INTER_LINEAR)
        supported &= projected > .5
    return supported


def track_details(predictions, frames, window, obj):
    """仅模型单帧漏检时延后发布一帧。连续消失或到达片尾时保留空结果。"""
    previous = pending = None
    for index, masks in predictions:
        box = window.box(index)
        full = window.restore(index, masks[obj])
        visible = full.any()
        if pending is not None:
            frame, missing, bounds = pending
            if visible:
                left, top, right, bottom = bounds
                missing[top:bottom, left:right] = _bridge_gap(
                    frames, frame, bounds, (previous, (index, full)))
            yield frame, {obj: missing}
            pending = previous = None
        if not visible and previous is not None:
            pending = index, full, box
        else:
            previous = (index, full) if visible else None
            yield index, {obj: full}
    if pending is not None:
        yield pending[0], {obj: pending[1]}


def preserve(masks, frame, base, exact, exclusive):
    """补点帧保留原分辨率结果。传播帧保留同一帧已有前景，其他编号沿用旧版。"""
    if not base or frame not in base['frames']:
        return
    folder = Path(base['dir'])
    previous = {}
    size = next(iter(masks.values())).shape[::-1]
    # 预览请求只带当前帧打过点的目标，互斥时其他目标的旧遮罩也要参与占位。
    for obj in base['objects'] if exclusive else masks:
        directory = folder / 'objects' / str(obj) if len(base['objects']) > 1 else folder
        previous[obj] = read_mask(directory / ('mask_%04d.png' % frame), size)
    occupied = np.logical_or.reduce(list(previous.values())) if exclusive else None
    for obj, mask in masks.items():
        if (frame, obj) in exact:
            mask = exact[frame, obj]
        elif obj not in base['edited']:
            mask = previous[obj]
        if exclusive:
            mask = mask & ~occupied
            occupied |= mask
        masks[obj] = previous[obj] | mask
