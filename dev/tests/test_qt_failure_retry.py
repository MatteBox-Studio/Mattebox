"""Failures select exact Qt cases; crashes and stale reports retain the contract."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import qt_failure_retry as retry


class QtFailureRetryTest(unittest.TestCase):
    def test_case_and_dataset_selection_deduplicates(self):
        data = 'FAIL!  : Suite::alpha(day) failed\nFAIL!  : Suite::alpha(day) again\nFAIL!  : Suite::beta() failed\n'
        self.assertEqual(retry.failed_methods(data, 'Fixture'), ['Fixture::alpha:day', 'Fixture::beta'])

    def test_unsupported_dataset_retries_method_and_setup_retries_contract(self):
        self.assertEqual(retry.failed_methods('FAIL! : Suite::alpha(a b) failed', 'Fixture'), ['Fixture::alpha'])
        self.assertEqual(retry.failed_methods('FAIL! : Suite::initTestCase() failed', 'Fixture'), [])

    def test_ctest_output_and_stale_or_crashed_fallback(self):
        with TemporaryDirectory() as directory:
            report = Path(directory) / 'case.txt'
            report.write_text('FAIL! : Suite::bad(case) failed\n', encoding='utf-8')
            details = {'tests': [{'command': ['/tmp/Fixture', '-o', str(report) + ',txt']}]}
            with patch.object(retry.subprocess, 'check_output', return_value=json.dumps(details)):
                self.assertEqual(retry.ctest_failure(directory, 'contract')['qt'], ['Fixture::bad:case'])
                self.assertEqual(retry.ctest_failure(directory, 'contract', started_ns=report.stat().st_mtime_ns + 1)['ctest'], ['contract'])
                report.write_text('crashed before Qt emitted a failure', encoding='utf-8')
                self.assertEqual(retry.ctest_failure(directory, 'contract')['ctest'], ['contract'])


if __name__ == '__main__':
    unittest.main()
