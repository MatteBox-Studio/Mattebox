"""Guard the disk-independent, bounded snapshot refresh route."""
from pathlib import Path
import unittest


class LiveSnapshotCaptureContract(unittest.TestCase):
    def test_refresh_has_no_filesystem_or_timer_gate(self):
        root = Path(__file__).resolve().parents[2]
        source = (root / "ui_runtime/cpp/ui/models/live_snapshot_capture.cpp").read_text(encoding="utf-8")
        for forbidden in ("QFile", "QLockFile", "QTimer", "waitForDone", "processEvents"):
            self.assertNotIn(forbidden, source)
        self.assertIn("maximumLiveCaptures=2", source)
        self.assertIn("QThreadPool::globalInstance()", source)
        self.assertIn("QFutureWatcher<DecodeResult>", source)
        self.assertIn("m_producer->invalidated()", source)


if __name__ == "__main__":
    unittest.main()
