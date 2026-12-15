"""An exited or skipped host is not completed resource acceptance."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from measure_total_workload import completed_workload, owned_process_role, parse_linux_private_residency


class WorkloadReceiptTests(unittest.TestCase):
    test_name = 'mixedUserOperationsKeepResourceLifetimesBounded'

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.output = Path(self.directory.name)

    def log(self, status):
        (self.output / 'host-test.txt').write_text(
            status + '   : HostAcceptance::' + self.test_name + '()\n', encoding='utf-8')

    def report(self, **changes):
        value = {'singleMainWindow': True, 'liveWindowTarget': 1, 'autoTrim': False,
                 'mainProcessSamples': [{'stage': 'natural-idle-32-seconds'}]}
        value.update(changes)
        (self.output / 'host.json').write_text(json.dumps(value), encoding='utf-8')

    def test_skipped_or_missing_test_cannot_certify_memory(self):
        self.report()
        self.assertFalse(completed_workload(self.output, self.test_name, True))
        self.log('SKIP')
        self.assertFalse(completed_workload(self.output, self.test_name, True))

    def test_pass_still_requires_final_state_and_the_selected_scope(self):
        self.log('PASS')
        self.assertFalse(completed_workload(self.output, self.test_name, True))
        self.report(mainProcessSamples=[{'stage': 'mixed-start'}])
        self.assertFalse(completed_workload(self.output, self.test_name, True))
        self.report(singleMainWindow=False)
        self.assertFalse(completed_workload(self.output, self.test_name, True))
        self.report(autoTrim=True)
        self.assertFalse(completed_workload(self.output, self.test_name, True))
        self.report()
        self.assertTrue(completed_workload(self.output, self.test_name, True))

    def test_corrupt_receipt_is_not_accepted(self):
        self.log('PASS')
        (self.output / 'host.json').write_text('{', encoding='utf-8')
        self.assertFalse(completed_workload(self.output, self.test_name, True))

    def test_linux_private_residency_separates_reclaimable_clean_pages(self):
        text = 'Rss: 90000 kB\nPrivate_Clean: 44000 kB\nPrivate_Dirty: 39000 kB\n'
        self.assertEqual(parse_linux_private_residency(text), (39000*1024, 44000*1024))
        self.assertIsNone(parse_linux_private_residency('Private_Dirty: 1 kB\n'))

    def test_platform_product_helpers_are_counted_by_owned_image(self):
        root = self.output
        for windows in (False, True):
            suffix = '.exe' if windows else ''
            entry = root / ('CustomProductAcceptance' + suffix)
            product = root / ('CustomProduct' + suffix)
            self.assertEqual(owned_process_role(entry, entry, [], 'CustomProduct', windows), ('main', None))
            self.assertEqual(owned_process_role(entry, product, ['--file-shell-artwork-host'], 'CustomProduct', windows), ('helper', 'shell-artwork'))
            self.assertEqual(owned_process_role(entry, product, [], 'CustomProduct', windows), (None, None))
            self.assertEqual(owned_process_role(entry, root / ('OtherProduct' + suffix), ['--file-shell-host'], 'CustomProduct', windows), (None, None))
            self.assertEqual(owned_process_role(entry, root / ('FrameDiagnostics' + suffix), [], 'CustomProduct', windows), ('diagnostic', None))


if __name__ == '__main__':
    unittest.main()
