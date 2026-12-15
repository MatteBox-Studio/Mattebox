"""Compact cumulative history: intermediate versions must still converge."""
import base64
import copy
import hashlib
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import update_baseline as baseline
from update_package_format import encode_manifest, sign_manifest
from cryptography.hazmat.primitives.asymmetric import rsa


class UpdateBaselineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        cls.public = cls.key.public_key()

    def snapshot(self, version, contents=None, profile='win-x64', product='Sample'):
        executable = product + ('.exe' if profile.startswith('win-') else '')
        values = {executable: b'launcher', 'runtime/' + executable: b'program', **(contents or {})}
        files = [dict(path=path, size=len(data), sha256=hashlib.sha256(data).hexdigest(),
                      mode=0o644 if profile.startswith('win-') else 0o755,
                      critical=path in (executable, 'runtime/' + executable), apply=True)
                 for path, data in sorted(values.items())]
        payload = encode_manifest(product, profile, version, files)
        return baseline.snapshot(payload, sign_manifest(self.key, payload), self.public, product, profile)

    def advance(self, previous, version, contents=None, **kwargs):
        return baseline.advance(previous, self.snapshot(version, contents), self.public, 'Sample', 'win-x64', **kwargs)

    def plan(self, state, **kwargs):
        return baseline.plan(state, self.public, 'Sample', 'win-x64', **kwargs)

    def test_reverted_and_transient_paths_survive_without_old_archives(self):
        first = self.advance(None, '1.0-release', {'runtime/value': b'A'})
        second = self.advance(first, '1.1-release', {'runtime/value': b'B', 'runtime/transient': b'created'})
        third = self.advance(second, '1.2-release', {'runtime/value': b'A'})
        self.assertEqual(self.plan(third), dict(minimum_version='1.0-release', apply=['runtime/value'], delete=['runtime/transient']))
        self.assertEqual(self.plan(third, revision=True)['minimum_version'], '1.1-release')
        self.assertEqual(first['dirty'], [])
        self.assertEqual(second['dirty'], ['runtime/transient', 'runtime/value'])

    def test_same_version_revisions_preserve_semantic_predecessor_and_reversions(self):
        first = self.advance(None, '1.0-release', {'runtime/value': b'A'})
        second = self.advance(first, '1.1-beta-9', {'runtime/value': b'A'})
        changed = self.advance(second, '1.1-beta-9', {'runtime/value': b'B'})
        reverted = self.advance(changed, '1.1.0-beta-9.0', {'runtime/value': b'A'})
        revision = self.plan(reverted, revision=True)
        self.assertEqual(revision['minimum_version'], '1.0-release')
        self.assertEqual(revision['apply'], ['runtime/value'])
        self.assertEqual(self.plan(reverted)['apply'], ['runtime/value'])
        with self.assertRaisesRegex(ValueError, 'downgrade'):
            self.advance(reverted, '1.1-beta-8')

    def test_major_and_explicit_reset_retain_direct_predecessor(self):
        original = self.advance(None, '1.0-release', {'runtime/old': b'A'})
        advanced = self.advance(original, '1.1-release', {'runtime/new': b'B'})
        for version, explicit in [('2.0-release', False), ('1.2-release', True)]:
            state = self.advance(advanced, version, {'runtime/new': b'C'}, reset=explicit)
            self.assertEqual(self.plan(state), dict(minimum_version=version, apply=[], delete=[]))
            self.assertEqual(self.plan(state, revision=True), dict(minimum_version='1.1-release', apply=['runtime/new'], delete=[]))

    def test_signed_round_trip_tampering_wrong_product_and_wrong_key(self):
        state = self.advance(self.advance(None, '1.0-release'), '1.1-release')
        raw = baseline.encode(state, self.key, 'Sample', 'win-x64')
        self.assertEqual(baseline.decode(raw, self.public, 'Sample', 'win-x64'), state)
        envelope = json.loads(raw)
        envelope['payload'] = base64.b64encode(base64.b64decode(envelope['payload']) + b' ').decode()
        with self.assertRaises(Exception):
            baseline.decode(json.dumps(envelope).encode(), self.public, 'Sample', 'win-x64')
        with self.assertRaises(ValueError):
            baseline.decode(raw, self.public, 'Other', 'win-x64')
        wrong = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        with self.assertRaises(Exception):
            baseline.decode(raw, wrong.public_key(), 'Sample', 'win-x64')

    def test_malformed_and_incomplete_dirty_sets_are_rejected(self):
        state = self.advance(self.advance(None, '1.0-release'), '1.1-release', {'runtime/new': b'new'})
        for dirty in ([], ['../escape'], ['config/preferences'], ['runtime/update.manifest'],
                      ['runtime/A', 'runtime/a'], ['runtime/new', 'runtime/new']):
            value = copy.deepcopy(state); value['dirty'] = dirty
            with self.subTest(dirty=dirty), self.assertRaises(ValueError):
                baseline.validate(value, self.public, 'Sample', 'win-x64')
        value = copy.deepcopy(state); value['revision']['dirty'] = []
        with self.assertRaises(ValueError):
            baseline.validate(value, self.public, 'Sample', 'win-x64')

    def test_storage_has_three_inventories_not_one_per_release_on_both_profiles(self):
        for profile in ('win-x64', 'linux-x64'):
            state = None
            for version in range(30):
                target = self.snapshot('1.' + str(version) + '-release', {'runtime/value': bytes([version])}, profile)
                state = baseline.advance(state, target, self.public, 'Sample', profile)
            self.assertEqual(json.dumps(state).count('"payload"'), 3)
            self.assertEqual(state['dirty'], ['runtime/value'])


if __name__ == '__main__':
    unittest.main()
