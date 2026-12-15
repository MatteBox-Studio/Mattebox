from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import release_git_backup as backup


class ReleaseGitBackupTests(unittest.TestCase):
    def setUp(self):
        self.temporary=TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.root=Path(self.temporary.name)
        backup.git(self.root,'init','-q')
        (self.root/'.gitignore').write_text('build/\nignored.txt\n',encoding='utf-8')
        (self.root/'source.txt').write_text('original',encoding='utf-8')
        backup.git(self.root,'add','.')
        backup.git(self.root,'-c','user.name=Fixture','-c','user.email=fixture@localhost','commit','-qm','initial')
        self.head=backup.git(self.root,'rev-parse','HEAD')
        self.release=dict(product='CRoundedFrame',version='0.1',profile='win-x64',channel='public',release_id='a'*64,verified=True)

    def test_commits_current_source_on_current_branch_without_changing_working_files(self):
        source=self.root/'source.txt';source.write_text('staged',encoding='utf-8');backup.git(self.root,'add','source.txt')
        source.write_text('working',encoding='utf-8');(self.root/'new.txt').write_text('new',encoding='utf-8')
        (self.root/'ignored.txt').write_text('private data',encoding='utf-8')
        index=(self.root/'.git/index').read_bytes()
        prepared=backup.prepare(self.root,'b'*64)
        self.assertEqual(backup.git(self.root,'for-each-ref','refs/heads/codex/'),b'')
        result=backup.finalize(prepared,self.release)
        self.assertEqual(backup.git(self.root,'show',result['commit']+':source.txt'),b'working')
        self.assertEqual(backup.git(self.root,'show',result['commit']+'^:source.txt'),b'original')
        self.assertEqual(backup.git(self.root,'show',result['commit']+':new.txt'),b'new')
        self.assertNotIn(b'ignored.txt',backup.git(self.root,'ls-tree','-r',result['commit']))
        self.assertEqual(backup.git(self.root,'status','--porcelain'),b'')
        self.assertEqual(backup.git(self.root,'rev-parse','HEAD').decode().strip(),result['commit'])
        self.assertEqual(backup.git(self.root,'for-each-ref','refs/heads/codex/'),b'')
        self.assertEqual(source.read_text(encoding='utf-8'),'working')

    def test_idempotent_verified_backup_and_unverified_publication_rejected(self):
        prepared=backup.prepare(self.root,'b'*64)
        with self.assertRaises(ValueError):backup.finalize(prepared,{**self.release,'verified':False})
        first=backup.after_verified(prepared,self.release)
        second=backup.after_verified(prepared,self.release)
        self.assertEqual(first['local_git_backup']['commit'],second['local_git_backup']['commit'])
        self.assertEqual(first['local_git_backup']['status'],'complete')

    def test_branch_advance_after_prepare_is_preserved(self):
        (self.root/'source.txt').write_text('release',encoding='utf-8')
        prepared=backup.prepare(self.root,'b'*64)
        backup.git(self.root,'add','.')
        backup.git(self.root,'commit','-qm','another change')
        head=backup.git(self.root,'rev-parse','HEAD')
        (self.root/'source.txt').write_text('later',encoding='utf-8')
        result=backup.finalize(prepared,self.release)
        self.assertEqual(result['commit'],head.decode().strip())
        self.assertEqual((self.root/'source.txt').read_text(),'later')

    def test_local_failure_keeps_verified_receipt_and_can_retry_without_publication(self):
        from unittest.mock import patch
        import json
        prepared=backup.prepare(self.root,'b'*64)
        with patch.object(backup,'finalize',side_effect=OSError('fixture lock')):
            result=backup.after_verified(prepared,self.release)
        self.assertTrue(result['verified'])
        self.assertEqual(result['local_git_backup']['status'],'pending')
        receipt=Path(result['local_git_backup']['receipt'])
        record=json.loads(receipt.read_text(encoding='utf-8'))
        retry=backup.after_verified(record['prepared'],record['publication'])
        self.assertEqual(retry['local_git_backup']['status'],'complete')
        self.assertEqual(backup.git(self.root,'rev-parse','HEAD').decode().strip(),retry['local_git_backup']['commit'])

    def test_publication_cannot_escape_receipt_directory(self):
        prepared=backup.prepare(self.root,'b'*64)
        with self.assertRaises(ValueError):backup.after_verified(prepared,{**self.release,'profile':'../../outside'})

    def test_github_retry_uses_original_local_backup_commit(self):
        (self.root/'source.txt').write_text('release',encoding='utf-8')
        backup.git(self.root,'config','releasebackup.authorName','1zmiao')
        backup.git(self.root,'config','releasebackup.authorEmail','1zmiao@users.noreply.github.com')
        prepared=backup.prepare(self.root,'b'*64)
        with patch.object(backup,'push_github',side_effect=OSError('offline')):
            first=backup.after_verified(prepared,self.release)
        commit=first['local_git_backup']['commit']
        self.assertEqual(first['github_git_backup']['status'],'pending')
        self.assertEqual(backup.git(self.root,'show','-s','--format=%an',commit).strip(),b'1zmiao')
        (self.root/'source.txt').write_text('later',encoding='utf-8')
        with patch.object(backup,'push_github',return_value={'status':'complete'}) as push:
            retry=backup.after_verified(prepared,self.release)
        push.assert_called_once_with(self.root.resolve(),commit)
        self.assertEqual(retry['github_git_backup']['status'],'complete')
        self.assertEqual((self.root/'source.txt').read_text(encoding='utf-8'),'later')


if __name__=='__main__':unittest.main()
