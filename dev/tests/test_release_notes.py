"""Canonical release notes, date ownership and packaged-document admission."""
from datetime import date
import importlib
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile
import json
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))


class ReleaseNotesTests(unittest.TestCase):
    def setUp(self):
        self.notes=importlib.import_module('release_notes')
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.path=self.root/'ui_runtime/config/ChangeLog.md'
        self.path.parent.mkdir(parents=True)

    def test_missing_wrong_empty_and_oversized_release_are_rejected(self):
        for text in ('# History','## v0.21\n- previous','## v0.22\n\n','## v0.22\n'+('x'*65536)):
            with self.subTest(text=text[:20]):
                with self.assertRaises(ValueError):self.notes.first_changelog_release_notes(text,'0.22')

    def test_first_section_only_and_formal_alias_not_prerelease(self):
        text='# History\n## v0.22 (2026-10-24)\n- current\n## v0.21\n- old\n'
        self.assertEqual(self.notes.first_changelog_release_notes(text,'0.22-release'),'## v0.22 (2026-10-24)\n- current\n')
        with self.assertRaises(ValueError):self.notes.first_changelog_release_notes(text,'0.22-beta-1')

    def test_date_update_preserves_body_history_bom_crlf_and_is_idempotent(self):
        original=b'\xef\xbb\xbf# History\r\n## v0.22 (2026-10-24)\r\n- current\r\n## v0.21 (2026-10-20)\r\n- old\r\n'
        self.path.write_bytes(original)
        self.notes.release_notes_for_publish(self.root,'0.22',publication_date=date(2026,10,25))
        self.assertEqual(self.path.read_bytes(),original.replace(b'2026-10-24',b'2026-10-25',1))
        before=self.path.stat().st_mtime_ns
        self.notes.release_notes_for_publish(self.root,'0.22',publication_date=date(2026,10,25))
        self.assertEqual(self.path.stat().st_mtime_ns,before)
        with self.assertRaises(ValueError):self.notes.release_notes_for_publish(self.root,'0.23',publication_date=date(2026,10,26))
        self.assertEqual(self.path.stat().st_mtime_ns,before)

    def test_override_cannot_bypass_repository_version_or_content(self):
        self.path.write_text('## v0.21\n- old\n',encoding='utf-8');override=self.root/'notes.md'
        override.write_text('## v0.22\n- override\n',encoding='utf-8')
        with self.assertRaises(ValueError):self.notes.release_notes_for_publish(self.root,'0.22',override)
        self.path.write_text('## v0.22\n- canonical\n',encoding='utf-8')
        with self.assertRaises(ValueError):self.notes.release_notes_for_publish(self.root,'0.22',override)

    def test_package_requires_exact_canonical_document(self):
        self.path.write_text('## v0.22\n- canonical\n',encoding='utf-8')
        for raw in (b'## v0.21\n- old\n',b'## v0.22\n- alternate\n',self.path.read_bytes()):
            archive=self.root/'full.zip'
            with zipfile.ZipFile(archive,'w') as package:package.writestr('runtime/ui_runtime/config/ChangeLog.md',raw)
            if raw==self.path.read_bytes():self.notes.require_bundled_changelog(archive,self.root,'0.22')
            else:
                with self.assertRaises(ValueError):self.notes.require_bundled_changelog(archive,self.root,'0.22')

    def test_fenced_examples_are_not_release_sections(self):
        text='```md\n## v99\n```\n## v0.22\n- body\n```md\n## v88\n```\n## v0.21\n- old\n'
        value=self.notes.first_changelog_release_notes(text,'0.22')
        self.assertIn('v88',value);self.assertNotIn('old',value)

    def test_frontends_refuse_missing_version_before_secrets_build_or_network(self):
        import publish_update
        import package_release
        config=self.root/'dev/config/application.json';config.parent.mkdir(parents=True)
        config.write_text(json.dumps(dict(product='Sample',version='0.22',manifest_url='',public_key_der_base64='')),encoding='utf-8')
        self.path.write_text('## v0.21\n- old\n',encoding='utf-8')
        override=self.root/'notes.md';override.write_text('## v0.22\n- bypass attempt\n',encoding='utf-8')
        for arguments in (['--build','--apply'],['--package','missing.zip','--apply'],['--package','missing.zip','--notes',str(override)]):
            with self.subTest(arguments=arguments),patch.object(publish_update,'ROOT',self.root),patch.object(sys,'argv',
                ['publish_update.py','--profile','win-x64','--channel','public','--application-config',str(config),*arguments]),\
                patch.object(publish_update,'PublisherSecrets',side_effect=AssertionError('secret access before gate')),\
                patch.object(publish_update,'GatewaySession',side_effect=AssertionError('network before gate')):
                with self.assertRaisesRegex(ValueError,'does not match'):publish_update.main()
        with patch.object(package_release,'ROOT',self.root),patch.object(sys,'argv',['package_release.py','--application-config',str(config)]),\
            patch.object(package_release,'release_credentials',side_effect=AssertionError('secret access before gate')):
            with self.assertRaisesRegex(ValueError,'does not match'):package_release.main()

    def test_concurrent_author_edit_is_not_overwritten(self):
        self.path.write_bytes(b'## v0.22\n- original\n')
        original=Path.read_bytes;reads=0
        def changing(path):
            nonlocal reads
            if path==self.path:
                reads+=1
                if reads==2:self.path.write_bytes(b'## v0.22\n- author edit\n')
            return original(path)
        with patch.object(Path,'read_bytes',changing):
            with self.assertRaisesRegex(RuntimeError,'author edits'):
                self.notes.release_notes_for_publish(self.root,'0.22',publication_date=date(2026,10,25))
        self.assertIn(b'author edit',self.path.read_bytes());self.assertFalse(list(self.path.parent.glob('.changelog-date-*')))

    def test_build_entry_orders_date_package_inventory_entry_and_source_guard(self):
        import publish_update
        import validate_frame
        self.path.write_bytes(b'## v0.22 (2000-01-01)\n- authored\n')
        args=SimpleNamespace(notes=None,profile='linux-x64',output=self.root/'delivery',application_config=self.root/'application.json',channel='public')
        application=dict(product='Sample',version='0.22');calls=[]
        def run(command,**kwargs):
            calls.append(command)
            if len(calls)==1:
                self.assertNotIn(b'2000-01-01',self.path.read_bytes())
                output=Path(command[command.index('--output')+1]);output.mkdir()
                (output/('Sample-v0.22-linux-x64-'+'a'*12+'.7z')).write_bytes(b'fixture')
                archive=Path(command[command.index('--update-package')+1])
                with zipfile.ZipFile(archive,'w') as package:package.writestr(self.notes.MEMBER,self.path.read_bytes())
            else:self.assertIn('verify_retail_release.py',command[1])
        with patch.object(publish_update,'ROOT',self.root),patch.object(publish_update.subprocess,'run',run),\
            patch.object(validate_frame,'source_digest',return_value='stable'):
            publish_update.build_publication(args,application)
        self.assertEqual(len(calls),2);self.assertTrue(args.package.exists());self.assertTrue(args.full_package.exists())

    def test_build_dry_run_does_not_rewrite_dates_or_open_credentials(self):
        import publish_update
        config=self.root/'dev/config/application.json';config.parent.mkdir(parents=True)
        config.write_text(json.dumps(dict(product='Sample',version='0.22',manifest_url='',public_key_der_base64='')),encoding='utf-8')
        original=b'## v0.22 (2000-01-01)\n- body\n';self.path.write_bytes(original)
        with patch.object(publish_update,'ROOT',self.root),patch.object(sys,'argv',['publish_update.py','--profile','win-x64',
            '--channel','public','--build','--application-config',str(config)]),\
            patch.object(publish_update,'PublisherSecrets',side_effect=AssertionError('dry-run secret access')):
            publish_update.main()
        self.assertEqual(self.path.read_bytes(),original)


if __name__=='__main__':unittest.main()
