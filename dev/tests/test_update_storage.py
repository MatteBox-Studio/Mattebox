import json
from pathlib import Path
import subprocess
import unittest

from dev.tools import update_storage as storage


ROOT = Path(__file__).resolve().parents[2]


class StorageTests(unittest.TestCase):
    def test_platform_outer_all_objects_at_most_three_levels(self):
        for profile in storage.RULES['profiles']:
            for version in ('0.2-release', '12.3.4-beta-2.1'):
                for kind in ('full', 'exact', 'cumulative', 'baseline', 'manifest'):
                    value = storage.key('CRoundedFrame', profile, version, kind, 'a' * 64)
                    parts = value.split('/')
                    self.assertEqual(parts[0], profile)
                    if kind in ('baseline', 'manifest'):
                        self.assertEqual(parts[1], 'metadata')
                        self.assertEqual(len(parts), 3)
                    else:
                        self.assertEqual(len(parts), 2)
                        self.assertTrue(parts[1].startswith('CRoundedFrame-'))
                    self.assertEqual(storage.parse_key(value, 'CRoundedFrame')['kind'], kind)
                    self.assertTrue(storage.matches_digest(value, 'CRoundedFrame', 'a' * 64))

    def test_legacy_remains_readable(self):
        for profile in storage.RULES['profiles']:
            for kind in ('full','exact','cumulative','baseline','manifest'):
                value=storage.key('CRoundedFrame',profile,'0.28',kind,'a'*64)
                self.assertEqual(storage.parse_key(value,'CRoundedFrame'),
                                 storage.parse_key(value.replace('CRoundedFrame','croundedframe'),'CRoundedFrame'))
        for folder, extension in (('releases', 'zip'), ('snapshots', 'json')):
            self.assertTrue(storage.parse_key(f'{folder}/win-x64/{"b" * 64}.{extension}',
                                              'CRoundedFrame')['legacy'])

    def test_metadata_rejects_extra_version_directory(self):
        value = storage.key('CRoundedFrame', 'linux-x64', '0.2-release', 'baseline', 'a' * 64)
        for invalid in (value.replace('/metadata/', '/metadata/0.2-release/'),
                        value.replace('/metadata/', '/versions/0.2-release/'),
                        value.replace('/metadata/', '/packages/')):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                storage.parse_key(invalid, 'CRoundedFrame')

    def test_full_portable_container_and_short_digest(self):
        for profile in storage.RULES['profiles']:
            value=storage.key('CRoundedFrame',profile,'0.2-release','full','a'*64,'7z')
            self.assertEqual(storage.parse_key(value,'CRoundedFrame')['extension'],'7z')
            with self.assertRaises(ValueError):storage.key('CRoundedFrame',profile,'0.2-release','exact','a'*64,'7z')
        value = storage.key('CRoundedFrame', 'linux-x64', '0.2-release', 'full', 'a' * 64, 'tar.xz')
        self.assertEqual(storage.parse_key(value, 'CRoundedFrame')['extension'], 'tar.xz')
        self.assertFalse(storage.matches_digest(value, 'CRoundedFrame', 'b' * 64))
        with self.assertRaises(ValueError):
            storage.key('CRoundedFrame', 'linux-x64', '0.2-release', 'exact', 'a' * 64, 'tar.xz')

    def test_invalid_paths_rejected(self):
        value = storage.key('CRoundedFrame', 'win-x64', '0.2-release', 'full', 'a' * 64)
        for invalid in (value + '/extra', '../' + value, value.replace('win-x64/', 'linux-x64/', 1),
                        value.replace('win-x64/', 'win-x64/packages/', 1),
                        value.replace('win-x64/', 'win-x64/metadata/', 1), value.replace('.zip', '.json'),
                        value.replace('CRoundedFrame-', 'another-product-')):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                storage.parse_key(invalid, 'CRoundedFrame')

    def test_python_worker_contract_parity(self):
        vectors = []
        for profile in storage.RULES['profiles']:
            for kind in ('full', 'exact', 'cumulative', 'baseline', 'manifest'):
                vectors.append([profile, '1.2-release', kind, 'c' * 64])
            vectors.append([profile,'1.2-release','full','c'*64,'7z'])
        script = """
import { storageKey, parseStorageKey } from './dev/update_channel/storage.ts';
let input = ''; for await (const chunk of process.stdin) input += chunk;
console.log(JSON.stringify(JSON.parse(input).map(args => {
  const key = storageKey('CRoundedFrame', ...args);
  return [key, parseStorageKey(key, 'CRoundedFrame'), parseStorageKey(key.replace('CRoundedFrame','croundedframe'), 'CRoundedFrame')];
})));
"""
        result = subprocess.run(['node', '--experimental-strip-types', '--input-type=module', '-e', script],
                                input=json.dumps(vectors), text=True, capture_output=True, cwd=ROOT, check=True)
        actual = json.loads(result.stdout)
        expected = []
        for args in vectors:
            value = storage.key('CRoundedFrame', *args)
            expected.append([value, storage.parse_key(value, 'CRoundedFrame'),storage.parse_key(value.replace('CRoundedFrame','croundedframe'),'CRoundedFrame')])
        self.assertEqual(actual, expected)


if __name__ == '__main__':
    unittest.main()
