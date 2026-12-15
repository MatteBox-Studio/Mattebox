"""粗选重跟被中断后，旧帧可回看，补齐后才能发布。"""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'bridge'))
import selection_tracking as tracking


class TrackingVersions(unittest.TestCase):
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
