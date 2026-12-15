"""SAM3 和 SAM3.1 的本地视频推理。复用粗选的帧、目标编号和原片坐标。"""
from contextlib import nullcontext
from pathlib import Path

import numpy as np
import torch
from PIL import Image
from sam3 import model_builder
from sam3.model import decoder
from sam3.model.data_misc import NestedTensor
from sam3.model.sam3_image_processor import Sam3Processor
from torchvision.transforms.v2.functional import to_image

import corrections
from engine import EngineError


_INSTANCE_MATCH_IOU = .8


class _TrackingVision(torch.nn.Module):
    """共享检测器的视觉编码器。跟踪时仅返回交互和传播用的特征金字塔。"""
    def __init__(self, backbone):
        super().__init__()
        self.backbone = backbone

    def forward_image(self, image, **kwargs):
        return self.backbone.forward_image(image, **dict(kwargs, need_sam3_out=False))


class _Frames:
    def __init__(self, frames, transform):
        self.frames = frames
        self.transform = transform
        if hasattr(frames, 'window'):
            self.size = (frames.window.side,) * 2
            self.count = len(frames)
        elif hasattr(frames, 'reader'):
            src = frames.reader.source
            self.size = src['width'], src['height']
            self.count = len(frames)
        elif isinstance(frames, Image.Image):
            self.size, self.count = frames.size, 1
        else:
            self.count = len(list(Path(frames).glob('*.jpg')))
            self.size = corrections.source_image(frames, 0).size

    def __getitem__(self, index):
        if hasattr(self.frames, 'window'):
            image = corrections.source_image(self.frames.frames, index).crop(self.frames.window.box(index))
        elif isinstance(self.frames, Image.Image):
            image = self.frames
        elif hasattr(self.frames, 'reader'):
            image = self.frames.reader.image(index, proxy=True).convert('RGB')
        else:
            image = corrections.source_image(self.frames, index)
        return self.transform(to_image(image))


class Sam3Adapter:
    def __init__(self, path, device, multiplex):
        if device != 'cuda':
            raise EngineError('SAM3 系列需要可用的 NVIDIA 显卡和 CUDA 版 PyTorch。')
        self.multiplex = multiplex
        if multiplex:
            # 官方解码器强制使用 FlashAttention，Windows 版 PyTorch 缺少此内核。
            # 仅在粗选子进程中恢复 PyTorch 对注意力实现的自动选择。
            if not torch.backends.cuda.is_flash_attention_available():
                decoder.sdpa_kernel = lambda backend: nullcontext()
            wrapped = model_builder.build_sam3_multiplex_video_predictor(
                checkpoint_path=path, use_fa3=False, use_rope_real=False,
                compile=False, warm_up=False, async_loading_frames=False)
            # 官方封装默认常开 bfloat16，由工作区的计算精度参数统一控制。
            wrapped.bf16_context.__exit__(None, None, None)
            model = wrapped.model
            self.tracker = model.tracker.model
            self.tracker.backbone = _TrackingVision(model.detector.backbone)
        else:
            model = model_builder.build_sam3_video_model(checkpoint_path=path, load_from_HF=False,
                                                         device=device).eval()
            self.tracker = model.tracker
            self.tracker.backbone = model.detector.backbone
        self.tracker.eval()
        self.image_size = self.tracker.image_size
        self.processor = Sam3Processor(model.detector, resolution=self.image_size, device=device)

    @property
    def non_overlap_masks(self):
        return getattr(self.tracker, 'non_overlap_masks', False)

    def init_frames(self, frames, options):
        images = _Frames(frames, self.processor.transform)
        width, height = images.size
        state = self.tracker.init_state(video_height=height, video_width=width, num_frames=images.count,
                                        offload_video_to_cpu=True,
                                        offload_state_to_cpu=options.get('offload_state_to_cpu', False))
        state['images'] = images
        return state

    def reset_state(self, state):
        images = state['images']
        options = {'offload_state_to_cpu': state['offload_state_to_cpu']}
        cache = state['cached_features']
        state.clear()
        state.update(self.init_frames(images.frames, options), cached_features=cache)

    def _output(self, state, frame, ids, scores):
        # 3.1 的单次交互只返回本次修改的目标。预览还需同帧其余目标。
        if state.get('preview_frame') != frame:
            state['preview_frame'], state['preview_masks'] = frame, {}
        parts = state['preview_masks']
        parts.update(zip(ids, scores))
        return frame, list(parts), torch.stack(list(parts.values()))

    def add_new_points_or_box(self, inference_state, frame_idx, obj_id, points=None, labels=None, box=None):
        state = inference_state
        coords = torch.as_tensor(points, dtype=torch.float32) if points is not None else torch.empty(0, 2)
        tags = torch.as_tensor(labels, dtype=torch.int32) if labels is not None else torch.empty(0, dtype=torch.int32)
        if box is not None:
            coords = torch.cat([torch.as_tensor(box).reshape(2, 2), coords])
            tags = torch.cat([torch.tensor([2, 3], dtype=torch.int32), tags])
        coords = coords / torch.tensor([state['video_width'], state['video_height']])
        add = self.tracker.add_new_points if self.multiplex else self.tracker.add_new_points_or_box
        _, ids, _, scores = add(state, frame_idx, obj_id, coords, tags, clear_old_points=True)
        return self._output(state, frame_idx, ids, scores)

    def add_new_mask(self, state, frame, obj, mask):
        data = torch.as_tensor(np.ascontiguousarray(mask))
        if self.multiplex:
            result = self.tracker.add_new_masks(state, frame, [obj], data[None])
        else:
            result = self.tracker.add_new_mask(state, frame, obj, data)
        return self._output(state, frame, result[1], result[3])

    def propagate_in_video(self, state, **kwargs):
        if not state.get('prepared'):
            self.tracker.propagate_in_video_preflight(state)
            state['prepared'] = True
        for frame, ids, _, masks, _ in self.tracker.propagate_in_video(state, tqdm_disable=True, **kwargs):
            yield frame, ids, masks

    def crop_scores(self, image, points, labels):
        state = self.init_frames(image, {})
        return self.add_new_points_or_box(state, 0, 1, points, labels)[2][0, 0].float().cpu().numpy()

    def text_mask(self, state, prompt, threshold):
        frame = prompt['frame']
        image = state['images'][frame][None].cuda()
        backbone = self.processor.model.backbone
        if self.multiplex:
            features = backbone.forward_image(NestedTensor(image, None), need_interactive_out=False,
                                              need_propagation_out=False)
        else:
            features = backbone.forward_image(image)
        self.processor.set_confidence_threshold(prompt['confidence'])
        result = self.processor.set_text_prompt(prompt['text'], dict(
            backbone_out=features, original_height=state['video_height'], original_width=state['video_width']))
        parts = (result['masks_logits'][:, 0] > torch.sigmoid(torch.tensor(threshold))).cpu().numpy()
        if prompt['box'] is not None:
            x1, y1, x2, y2 = map(int, prompt['box'])
            parts = parts[parts[:, y1:y2, x1:x2].any(axis=(1, 2))]
        if not parts.any():
            raise EngineError('没有识别到「%s」，请降低识别置信度、调整框选或换一个英文描述。' % prompt['text'])
        mask = parts.any(axis=0)
        if prompt['points'] is not None:
            original = None
            excluded = np.zeros(mask.shape, dtype=bool)
            for (x, y), label in zip(prompt['points'].astype(int), prompt['labels']):
                if label and not mask[y, x]:
                    try:
                        corrections.add_detail(self, state, state['images'].frames,
                                               dict(frame=frame, obj_id=prompt['obj_id'], add_points=[[x, y]]),
                                               mask, threshold)
                    except ValueError as exc:
                        raise EngineError(str(exc)) from exc
                elif not label and mask[y, x]:
                    if original is None:
                        original = corrections.source_image(state['images'].frames, frame)
                    part = self.crop_scores(original, [[x, y]], [1]) > threshold
                    # 整体减选沿用文字检测的实例边界，避免两次分割的边缘差留下碎片。
                    # 只点中局部时仍按点选轮廓扣除。
                    hits = np.flatnonzero(parts[:, y, x])
                    if len(hits) == 1:
                        instance = parts[hits[0]]
                        if (instance & part).sum() >= _INSTANCE_MATCH_IOU * (instance | part).sum():
                            excluded |= instance
                            continue
                    region = corrections._component(part & mask, x, y)
                    if region is not None:
                        excluded |= region
            mask &= ~excluded
        return mask
