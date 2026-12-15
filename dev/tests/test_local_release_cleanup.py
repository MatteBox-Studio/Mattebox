import sys
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch,Mock

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from local_release_cleanup import prune


class LocalReleaseCleanupTests(unittest.TestCase):
    def test_only_the_published_profiles_unreferenced_owned_archives_retire(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);dist=root/'dist';dist.mkdir()
            old=dist/'old-batch';old.mkdir()
            names=['CRoundedFrame-v0.31-win-x64-aaaaaaaaaaaa.7z',
                   'CRoundedFrame-v0.33-win-x64-bbbbbbbbbbbb.7z',
                   'CRoundedFrame-v0.32-linux-x64-cccccccccccc.7z','user-data.zip']
            for name in names:(old/name).write_bytes(b'archive')
            baseline=dist/'CRoundedFrame-v0.30-win-x64-dddddddddddd.7z';baseline.write_bytes(b'bridge')
            busy=dist/'CRoundedFrame-v0.29-win-x64-eeeeeeeeeeee.7z';busy.write_bytes(b'upload')
            removed=[]
            def retire(path):removed.append(path.name);path.unlink()
            report=prune(root,'CRoundedFrame','win-x64',{names[1],baseline.name},
                         apply=True,references=[str(busy).replace('\\','/').casefold()],retire=retire)
            self.assertEqual(removed,[names[0]]);self.assertEqual(len(report['skipped']),1)
            self.assertTrue((old/names[1]).exists());self.assertTrue((old/names[2]).exists())
            self.assertTrue((old/names[3]).exists());self.assertTrue(baseline.exists());self.assertTrue(busy.exists())

    def test_preview_and_explicit_local_inputs_are_preserved(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);dist=root/'dist';dist.mkdir();path=dist/'CRoundedFrame-v0.31-win-x64-aaaaaaaaaaaa.7z';path.write_bytes(b'archive')
            self.assertEqual(prune(root,'CRoundedFrame','win-x64',set(),[path],references=[])['candidates'],[])
            self.assertEqual(len(prune(root,'CRoundedFrame','win-x64',set(),references=[])['candidates']),1)
            self.assertTrue(path.exists())

    def test_post_commit_cleanup_uses_both_signed_channels_and_preserves_success_on_failure(self):
        import publish_update
        session=Mock();session.gateway.side_effect=[({}, {'state':{'slot':'public'}}),({}, {'state':{'slot':'candidate'}})]
        import base64
        encode=lambda name:base64.b64encode(name.encode()).decode()
        fields=[{'full.win-x64.file_name':encode('public.7z')},{'asset.win-x64.file_name':encode('candidate.zip')}]
        result={'verified':True}
        with patch('publish_update.verified_release',side_effect=fields),patch('local_release_cleanup.prune',return_value={'skipped':[]}) as prune:
            publish_update.finish_local_cleanup(result,session,'https://fixture','token',{'product':'CRoundedFrame'},'win-x64')
            self.assertEqual(prune.call_args.args[3],{'public.7z','candidate.zip'})
        session.gateway.side_effect=OSError('offline')
        publish_update.finish_local_cleanup(result,session,'https://fixture','token',{'product':'CRoundedFrame'},'win-x64')
        self.assertTrue(result['verified']);self.assertTrue(result['local_cleanup_pending'])


if __name__=='__main__':unittest.main()
