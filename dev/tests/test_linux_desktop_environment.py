"""The namespace privilege boundary must not silently select system chrome."""
import os
from pathlib import Path
import sys
import unittest
import io
from unittest.mock import Mock
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import isolated_linux_desktop as desktop


class NamespaceEnvironmentTest(unittest.TestCase):
    def test_native_services_use_the_owned_bus_and_retire_after_command_exit(self):
        source=Path(desktop.__file__).read_text(encoding='utf-8')
        self.assertIn("['dbus-run-session', '--', *command]", source)
        self.assertIn('os.killpg(child.pid, signal.SIGTERM)', source)
        self.assertIn("('WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'SESSION_MANAGER')", source)
    def test_display_number_waits_for_complete_protocol_line(self):
        server=Mock();server.poll.return_value=None
        with patch.object(desktop.os,'pipe',return_value=(10,11)), \
             patch.object(desktop.os,'close'), \
             patch.object(desktop.os,'read',side_effect=[b'1',b'2\n']), \
             patch.object(desktop.select,'select',return_value=([10],[],[])), \
             patch.object(desktop.subprocess,'Popen',return_value=server):
            actual,display=desktop.start_display(lambda fd:['owned-server',str(fd)],{},io.StringIO())
        self.assertIs(actual,server);self.assertEqual(display,':12')
    def test_display_number_rejects_incomplete_or_extra_lines_and_retires_owner(self):
        for chunks in ([b'12',b''],[b'12\n34\n']):
            server=Mock()
            with self.subTest(chunks=chunks), \
                 patch.object(desktop.os,'pipe',return_value=(10,11)), \
                 patch.object(desktop.os,'close'), \
                 patch.object(desktop.os,'read',side_effect=chunks), \
                 patch.object(desktop.select,'select',return_value=([10],[],[])), \
                 patch.object(desktop.subprocess,'Popen',return_value=server), \
                 patch.object(desktop,'_terminate') as retire:
                with self.assertRaisesRegex(RuntimeError,'did not publish'):
                    desktop.start_display(lambda fd:['owned-server',str(fd)],{},io.StringIO())
                retire.assert_called_once_with(server)
    def test_automated_desktop_is_visible_below_without_activation(self):
        source=Path(desktop.__file__).read_text(encoding='utf-8')
        self.assertIn("elif host:result+=['-parent',str(host.window)]",source)
        self.assertIn('lifetime.callback(host.close)',source)
        self.assertIn('host.show_below()',source)
        self.assertIn('_isolate_automated_desktop_input(display, server)',source)
        self.assertIn('FRAME_DESKTOP_PREVIEW_DIRECTORY',source)
        self.assertIn('DesktopCapture(display,preview)',source)
    def test_configuration_is_restored_only_after_privilege_drop(self):
        environment = {'FRAMELESS_FORCE_CUSTOM_CHROME': '1',
                       'FRAME_MIXED_FIXTURES': '/owned/corpus',
                       'FRAME_MIXED_MEMORY_REPORT': '/owned/result.json',
                       'FRAME_MEMORY_SINGLE_WINDOW': '1',
                       'FRAME_WORKLOAD_HELPER_ATTRIBUTION': '1',
                       'FRAME_DESKTOP_PREVIEW_DIRECTORY':'/owned/frames',
                       'QT_QPA_PLATFORM': 'xcb', 'LD_LIBRARY_PATH': '/local/qt/lib',
                       'WIDGETS_THEME': 'dark', 'UNRELATED_SECRET': 'not-forwarded'}
        with patch.dict(os.environ, environment, clear=True), \
             patch.object(os, 'getuid', return_value=1000, create=True), \
             patch.object(os, 'getgid', return_value=1000, create=True):
            command = desktop.namespace_command(['--', '/local/app'])
        self.assertIn('exec setpriv', command[8])
        env_index = command.index('env')
        self.assertGreater(env_index, command.index('1000'))
        for key, value in environment.items():
            if key != 'UNRELATED_SECRET':
                self.assertIn(f'{key}={value}', command[env_index:])
        self.assertNotIn('UNRELATED_SECRET=not-forwarded', command)


if __name__ == '__main__':
    unittest.main()
