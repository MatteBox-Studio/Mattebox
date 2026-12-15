"""Input isolation rejects the host display and foreign device inventories."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import desktop_reference as reference


class DesktopIsolationTest(unittest.TestCase):
    def inventory(self):
        return [dict(name=name, use=role, id=index, enabled=True)
                for index, (name, role) in enumerate((
                    ('Xephyr virtual keyboard', 4), ('Xephyr virtual mouse', 3),
                    ('Virtual core XTEST pointer', 3), ('Virtual core XTEST keyboard', 4)), 4)]

    def test_only_owned_host_devices_are_disabled(self):
        self.assertEqual(reference._host_input_device_ids(self.inventory()), [4, 5])

    def test_foreign_inventory_is_rejected(self):
        devices = self.inventory()
        devices.append(dict(name='Physical mouse', use=3, id=99, enabled=True))
        with self.assertRaisesRegex(RuntimeError, 'Unexpected input device'):
            reference._host_input_device_ids(devices)

    def test_disabled_xtest_is_rejected(self):
        devices = self.inventory()
        devices[-1]['enabled'] = False
        with self.assertRaisesRegex(RuntimeError, 'XTest'):
            reference._host_input_device_ids(devices)

    def test_host_display_is_rejected_before_loading_native_libraries(self):
        with patch.dict(reference.os.environ, {'DISPLAY': ':0'}), \
                patch.object(reference.ctypes, 'CDLL') as load:
            with self.assertRaisesRegex(RuntimeError, 'parent display'):
                reference._isolate_automated_desktop_input(':0.0', None)
            load.assert_not_called()

    def test_foreign_server_is_rejected(self):
        owner = SimpleNamespace(poll=lambda: None, args=['foreign-server'])
        with patch.dict(reference.os.environ, {'DISPLAY': ':0'}):
            with self.assertRaisesRegex(RuntimeError, 'owned Xephyr'):
                reference._isolate_automated_desktop_input(':10', owner)


if __name__ == '__main__':
    unittest.main()
