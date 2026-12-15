"""Thresholds fail closed; import exemptions require both cap and digest."""
import hashlib
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools'))
from check_source_ownership import audit


class SourceOwnershipTest(unittest.TestCase):
    def check(self, count, record=None, imported=False, drift=False):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            name = 'ui_runtime/cpp/owner.cpp'
            path = root/name
            path.parent.mkdir(parents=True)
            raw = b'// source\n' * count
            path.write_bytes(raw)
            policy = {'audits': {}, 'imported': {}}
            if record is not None:
                policy['audits'][name] = dict(record, source_sha256=hashlib.sha256(raw).hexdigest(), max_lines=count)
            if imported:
                (root/'manifest.json').write_text(json.dumps({'output_sha256': {
                    name: 'stale' if drift else hashlib.sha256(raw).hexdigest()}}), encoding='utf-8')
                policy['imported'][name] = dict(owner='Platform', reason='Pinned backend', manifest='manifest.json', max_lines=1647)
            return audit(root, policy)[0]

    def test_threshold_boundary(self):
        self.assertFalse(self.check(1500))
        self.assertIn('responsibility audit', self.check(1501)[0])

    def test_audit_requires_all_responsibility_fields(self):
        self.assertTrue(self.check(1501, {'owner': 'Owner'}))
        self.assertFalse(self.check(1501, dict(owner='Owner', responsibility='Only one job',
                                             split_plan='Separate next job', regression_evidence='Matrix')))

    def test_hard_limit_cannot_be_bypassed_by_audit(self):
        self.assertIn('exceeds 2000', self.check(2001, dict(owner='Owner', responsibility='Job',
                      split_plan='Plan', regression_evidence='Matrix'))[0])

    def test_import_requires_hash_and_frozen_cap(self):
        self.assertFalse(self.check(1647, imported=True))
        self.assertTrue(self.check(1648, imported=True))
        self.assertTrue(self.check(1647, imported=True, drift=True))


if __name__ == '__main__':
    unittest.main()
