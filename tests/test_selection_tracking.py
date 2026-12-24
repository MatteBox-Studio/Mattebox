"""粗选重跟被中断后，旧帧可回看，补齐后才能发布。"""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'bridge'))
sys.path.insert(0, str(ROOT))
import selection_tracking as tracking
from modules.sam2 import corrections, engine
from matte_tasks import _check_prompts
from common import BridgeError


class TrackingVersions(unittest.TestCase):
    def test_text_prompt_with_point_correction(self):
        prompt = dict(frame=1, obj_id=4, text=' person ')
        params = dict(prompts=[prompt], model='sam3.1', text_confidence=.85)
        source = dict(width=64, height=48)
        self.assertEqual(_check_prompts(params, source, 2), [1])
        for invalid in [dict(model='efficienttam_s_512'), dict(text_confidence=1.1),
                        dict(prompts=[dict(prompt, text='  ')])]:
            with self.assertRaises(BridgeError):
                _check_prompts(dict(params, **invalid), source, 2)
        params['prompts'].append(dict(frame=1, obj_id=4, points=[[5, 7]], labels=[0]))
        entry, = engine.prompt_sets(params, 2, (64, 48))
        self.assertEqual((entry['text'], entry['confidence'], entry['obj_id']), ('person', .85, 4))
        self.assertEqual(entry['labels'].tolist(), [0])

    def test_new_model_or_confidence_discards_previous_masks(self):
        params = dict(frame_dir='clip', model='sam3.1', text_confidence=.85)
        old = dict(source='clip', settings=tracking._settings(params), frames=[1])
        params['previous_track'] = old
        self.assertEqual(tracking._previous(params), old)
        for change in [dict(model='sam3'), dict(model='sam2.1_hiera_large'), dict(text_confidence=.6)]:
            self.assertFalse(tracking._previous(dict(params, **change)))

    def test_only_bridge_isolated_detail_gaps_supported_on_both_sides(self):
        with tempfile.TemporaryDirectory() as root:
            window = corrections.DetailWindow((96, 128), 64, 6, (64, 48))
            a = np.zeros((64, 64), bool)
            a[20:40, 30:36] = True
            b = np.roll(a, 3, axis=1)
            empty = np.zeros_like(a)
            for i in (4, 5, 6):
                Image.new('L', (128, 96), 100).save(Path(root) / ('%d.jpg' % i))
            parts = [a, empty, b, empty, empty, a, empty]
            predictions = ((6 - i, {1: part}) for i, part in enumerate(parts))
            out = dict(corrections.track_details(predictions, root, window, 1))
            self.assertEqual(list(out), list(range(6, -1, -1)))
            np.testing.assert_array_equal(out[5][1], out[6][1] & out[4][1])
            self.assertTrue(out[5][1].any())
            for frame in (3, 2, 0):
                self.assertFalse(out[frame][1].any())

    def test_detail_window_tracks_original_pixels_and_resets_for_reverse(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / 'mask_0003.png'
            old = np.zeros((540, 960), bool)
            old[40:420, 600:800] = True
            Image.fromarray(old).save(path)
            corrected = old.copy()
            corrected[0:33, 4:12] = True
            seed = dict(frame=3, obj_id=1, path=path)
            exact = {(3, 1): corrected}
            window, obj, delta = corrections.detail_window([seed], exact, 3, 1024)
            self.assertEqual(obj, 1)
            self.assertEqual(delta.shape, (window.side, window.side))
            self.assertLess(window.side, old.shape[0])
            np.testing.assert_array_equal(window.restore(3, delta), corrected & ~old)
            moving = np.zeros_like(delta)
            moving[-41:-8, -36:-28] = True
            next_frame = window.restore(4, moving)
            self.assertTrue(next_frame[window.side - 16, window.side - 31])
            self.assertNotEqual(window.box(5), window.initial)
            self.assertEqual(window.box(3), window.initial)
            window.restore(3, delta)
            self.assertEqual(window.box(2), window.initial)
            corrected[330:345, 402:432] = True
            self.assertIsNone(corrections.detail_window([seed], exact, 3, 1024))

    def test_append_only_on_same_source(self):
        ref = dict(frame=0, obj_id=1, points=[[2, 3], [12, 5]], labels=[1, 1])
        extra = dict(frame=2, obj_id=1, points=[[4, 4]], labels=[1])
        with tempfile.TemporaryDirectory() as root:
            for i in [0, 2]:
                Image.new('L', (16, 8), 255).save(Path(root) / ('mask_%04d.png' % i))
            old = dict(dir=root, source='clip', frames=[0, 2], objects=[1], prompts=[ref],
                       settings=tracking._settings({}))
            params = dict(frame_idx=2, frame_dir='clip', previous_track=old, prompts=[ref, extra])
            seeds = tracking.seeds(params, 2)
            self.assertEqual([s['add_points'] for s in seeds], [[], [[4, 4]]])
            self.assertEqual(tracking.seeds(dict(params, prompts=[extra])), [seeds[1]])
            for edit in [dict(prompts=[extra]), dict(prompts=[ref, dict(extra, labels=[0])]),
                         dict(prompts=[dict(ref, points=[[2, 4], [12, 5]]), extra]),
                         dict(prompts=[ref, dict(extra, box=[1, 1, 5, 6])]),
                         dict(frame_dir='other'), dict(threshold=1.), dict(model='different')]:
                self.assertFalse(any('add_points' in s for s in tracking.seeds(dict(params, **edit), 2)))
            updated = Path(root) / 'updated'
            updated.mkdir()
            Image.new('L', (16, 8), 255).save(updated / 'mask_0002.png')
            params['previous_track'] = dict(old, dir=str(updated), prompts=[ref, extra],
                                            additions=[seeds[1]])
            self.assertEqual(tracking.seeds(params, 2), [seeds[1]])
            params['prompts'] = [ref, dict(extra, points=[[4, 4], [3, 5]], labels=[1, 1])]
            next_seed, = tracking.seeds(params, 2)
            self.assertEqual(next_seed['add_points'], [[3, 5]])
            self.assertEqual(Path(next_seed['path']).parent, updated)

    def test_two_people_one_target_survive_correction_and_propagation(self):
        with tempfile.TemporaryDirectory() as root:
            before = np.zeros((20, 36), bool)
            before[4:18, 5:12] = before[6:19, 25:32] = True
            corrected = before.copy()
            corrected[5:13, 4] = True
            base = dict(dir=root, objects=[1], frames=[0, 1], edited=[1])
            for i in base['frames']:
                Image.fromarray(before).save(Path(root) / ('mask_%04d.png' % i))
                prediction = np.zeros_like(before)
                prediction[6:12, 4:8] = True
                masks = {1: prediction}
                corrections.preserve(masks, i, base, {(1, 1): corrected}, False)
                self.assertTrue(masks[1][before].all())
                self.assertTrue(masks[1][8, 4])
                if i == 1:
                    np.testing.assert_array_equal(masks[1], corrected)

    def test_exclusive_edit_does_not_claim_second_object(self):
        with tempfile.TemporaryDirectory() as root:
            base = dict(dir=root, objects=[1, 2], frames=[0], edited=[1])
            masks = {}
            for obj in base['objects']:
                folder = Path(root) / 'objects' / str(obj)
                folder.mkdir(parents=True)
                old = np.zeros((6, 10), bool)
                old[:, obj * 3] = True
                Image.fromarray(old).save(folder / 'mask_0000.png')
                masks[obj] = np.ones_like(old)
            corrections.preserve(masks, 0, base, {}, True)
            np.testing.assert_array_equal(masks[2], old)
            self.assertFalse((masks[1] & masks[2]).any())
            preview = {1: np.ones_like(old)}
            corrections.preserve(preview, 0, base, {}, True)
            np.testing.assert_array_equal(preview[1], masks[1])

    def test_timeline_window_limits_tracking(self):
        seen = []

        def run(payload, frames):
            for frame in frames:
                seen.append(frame)
                Image.new('L', (8, 8), 255).save(
                    Path(payload['out_dir']) / ('mask_%04d.png' % frame))
            return {}

        with tempfile.TemporaryDirectory() as root:
            params = dict(node_id='select', out_dir=root, track_start=3,
                          start_frame=2, end_frame=4,
                          prompts=[dict(frame=3, obj_id=1, points=[[3, 4]], labels=[1])])
            outputs = tracking.track(params, 6, run)['outputs']
            self.assertEqual(sorted(seen), [2, 3, 4])
            self.assertEqual(outputs['frame_count'], 3)
            self.assertEqual([Path(f).name for f in outputs['mask']['files']],
                             ['mask_0000.png', 'mask_0001.png',
                              'mask_0002.png'])
        with tempfile.TemporaryDirectory() as root:
            params = dict(node_id='select', out_dir=root, track_start=5,
                          start_frame=1, end_frame=3,
                          prompts=[dict(frame=5, obj_id=1, points=[[3, 4]], labels=[1])])
            with self.assertRaises(tracking.BridgeError):
                tracking.track(params, 6, run)

    def test_rerun_start_snaps_to_nearest_prompt_frame(self):
        # 播放头停在无提示帧（31）整段重跑：起点自动吸附最近打点
        # 帧（40），SAM3.1 不再报 No existing output for frame 31。
        seen = {}

        def run(payload, frames):
            seen['track_start'] = payload['track_start']
            seen['frame_idx'] = payload['frame_idx']
            for frame in frames:
                Image.new('L', (8, 8), 255).save(
                    Path(payload['out_dir']) / ('mask_%04d.png' % frame))
            return {}

        with tempfile.TemporaryDirectory() as root:
            params = dict(
                node_id='select', out_dir=root, track_start=31,
                model='sam3.1', fill_hole=False,
                prompts=[dict(frame=0, obj_id=1, points=[[3, 4]], labels=[1]),
                         dict(frame=40, obj_id=1, points=[[3, 4]], labels=[1])])
            outputs = tracking.track(params, 51, run)['outputs']
            self.assertEqual(seen, {'track_start': 40, 'frame_idx': 40})
            self.assertEqual(outputs['frame_count'], 51)

    def test_interrupted_correction(self):
        def write_frame(payload, index, value):
            path = Path(payload['out_dir']) / ('mask_%04d.png' % index)
            Image.new('L', (8, 8), value).save(path)

        def run(payload, frames):
            for frame in frames:
                write_frame(payload, frame, 255)
            return {}

        def interrupt(payload, frames):
            write_frame(payload, frames[-1], 128)
            raise tracking.BridgeError('TASK_STOPPED', '已停止')

        with tempfile.TemporaryDirectory() as root:
            params = dict(node_id='select', out_dir=root, track_start=3,
                          video_source={'id': 'original'},
                          prompts=[dict(frame=3, obj_id=1, points=[[3, 4]], labels=[1])])
            initial = tracking.track(params, 6, run)['outputs']
            params.update(previous_track=initial['tracking'], track_direction='backward',
                          track_start=2, prompts=params['prompts'] + [
                              dict(frame=2, obj_id=1, points=[[6, 5]], labels=[0])])
            with patch.object(tracking, '_set_partial') as partial:
                with self.assertRaises(tracking.BridgeError) as stopped:
                    tracking.track(params, 6, interrupt)
                self.assertEqual(stopped.exception.code, 'TASK_STOPPED')
                saved = partial.call_args.kwargs['outputs']
            self.assertEqual(saved['tracking']['pending'], [0, 1])
            self.assertEqual(saved['tracking']['frames'], list(range(6)))
            self.assertNotIn('mask', saved)
            params.update(previous_track=saved['tracking'], track_step=True)
            step = tracking.track(params, 6, run)['outputs']
            self.assertEqual(step['tracking']['pending'], [0])
            self.assertNotIn('mask', step)
            params.update(previous_track=step['tracking'], track_start=1)
            completed = tracking.track(params, 6, run)['outputs']
            self.assertEqual(len(completed['mask']['files']), 6)
            self.assertEqual(completed['tracking']['pending'], [])
            params['video_source'] = {'id': 'replacement'}
            with self.assertRaisesRegex(tracking.BridgeError, '没有可减选'):
                tracking.track(params, 6, run)
