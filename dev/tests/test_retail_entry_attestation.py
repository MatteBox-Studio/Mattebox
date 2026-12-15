"""Publication requires the extracted runtime entry tested for these exact inputs."""
import base64
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import verify_retail_release as entry


class EntryAttestationTests(unittest.TestCase):
    def test_publisher_rejects_a_signed_but_never_started_target_before_network(self):
        import json
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        from build_update_package import build
        import publish_update as publisher
        key=rsa.generate_private_key(public_exponent=65537,key_size=2048)
        public=key.public_key().public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
        private=key.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption())
        class Store:
            def __init__(self,product):pass
            def get(self,purpose):return private if purpose=='signing-key' else None
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);stage=root/'program';(stage/'runtime').mkdir(parents=True)
            for name in ('Sample.exe','runtime/Sample.exe'):(stage/name).write_bytes(b'not an executable')
            archive=root/'native.zip';build(stage,archive,'Sample','win-x64','1.2-release',key)
            app=dict(product='Sample',version='1.2-release',manifest_url='https://updates.example/manifest',
                     public_key_der_base64=base64.b64encode(public).decode())
            config=root/'application.json';config.write_text(json.dumps(app),encoding='utf-8')
            notes=root/'ui_runtime/config/ChangeLog.md';notes.parent.mkdir(parents=True)
            notes.write_text('## v1.2-release (2026-01-01)\n\nNotes.\n',encoding='utf-8')
            with patch.object(publisher,'ROOT',root),patch.object(publisher,'PublisherSecrets',Store), \
                    patch('validate_frame.source_digest',return_value='a'*64), \
                    patch('release_git_backup.prepare',return_value={}), \
                    patch.object(publisher,'require_bundled_changelog'), \
                    patch.object(sys,'argv',['publish_update.py','--profile','win-x64','--channel','candidate',
                        '--application-config',str(config),'--package',str(archive),'--apply']), \
                    patch.object(publisher,'GatewaySession',side_effect=AssertionError('Unaccepted target reached network')) as network:
                with self.assertRaisesRegex(RuntimeError,'entry acceptance'):publisher.main()
                network.assert_not_called()

    def test_missing_or_mismatched_entry_proof_cannot_admit_publication(self):
        app=dict(product='Sample',version='1.2-release',public_key_der_base64=base64.b64encode(b'public-key').decode())
        asset=dict(size=100,sha256='c'*64)
        evidence=dict(profile='linux-x64',version='1.2-release',release_id='b'*64,
                      double_layer_verified=True,signed_inventory_verified=True,exit_code=0)
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            with self.assertRaisesRegex(RuntimeError,'entry acceptance'):
                entry.require_entry_acceptance(root,app,'linux-x64','b'*64,'a'*64)
            entry.record_entry_acceptance(root,app,evidence,asset,'a'*64)
            entry.require_entry_acceptance(root,app,'linux-x64','b'*64,'a'*64,asset)
            for changed in (dict(app,product='Other'),dict(app,version='1.3-release'),dict(app,manifest_url='https://other.example/manifest'),
                            dict(app,public_key_der_base64=base64.b64encode(b'other-key').decode())):
                with self.assertRaisesRegex(RuntimeError,'entry acceptance'):
                    entry.require_entry_acceptance(root,changed,'linux-x64','b'*64,'a'*64)
            for profile,release,source,archive in [('win-x64','b'*64,'a'*64,asset),
                    ('linux-x64','d'*64,'a'*64,asset),('linux-x64','b'*64,'e'*64,asset),
                    ('linux-x64','b'*64,'a'*64,dict(asset,sha256='f'*64))]:
                with self.assertRaisesRegex(RuntimeError,'entry acceptance'):
                    entry.require_entry_acceptance(root,app,profile,release,source,archive)

    def test_failed_or_partial_entry_results_never_create_a_receipt(self):
        app=dict(product='Sample',version='1.2-release',public_key_der_base64=base64.b64encode(b'public-key').decode())
        evidence=dict(profile='win-x64',version='1.2-release',release_id='b'*64,
                      double_layer_verified=True,signed_inventory_verified=True,exit_code=0)
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            for changes in (dict(),dict(exit_code=1),dict(signed_inventory_verified=False),dict(double_layer_verified=False)):
                with self.assertRaises(RuntimeError):
                    entry.record_entry_acceptance(root,app,dict(evidence,**changes),dict(size=100,sha256='c'*64),'a'*64)
            self.assertFalse((root/'build/release/reports').exists())


if __name__=='__main__':unittest.main()
