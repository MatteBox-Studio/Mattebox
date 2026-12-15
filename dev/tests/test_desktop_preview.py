"""Preview transport is bounded, read-only and non-activating before mapping."""
from pathlib import Path
import struct
import sys
import unittest
import zlib
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from desktop_capture import png

class PreviewTests(unittest.TestCase):
    def test_png_preserves_bgra_colors_and_bounds(self):
        data=png(2,1,bytes([0,0,255,0,0,255,0,0]),8)
        self.assertEqual(data[:8],b'\x89PNG\r\n\x1a\n');offset=8;pixels=b''
        while offset<len(data):
            length=struct.unpack('!I',data[offset:offset+4])[0];kind=data[offset+4:offset+8];payload=data[offset+8:offset+8+length]
            self.assertEqual(zlib.crc32(kind+payload),struct.unpack('!I',data[offset+8+length:offset+12+length])[0])
            if kind==b'IDAT':pixels+=payload
            offset+=length+12
        self.assertEqual(zlib.decompress(pixels),bytes([0,255,0,0,0,255,0]))
        for values in ((0,1,b'',0),(5000,1,b'',20000),(1,1,b'',0)):
            with self.assertRaises(ValueError):png(*values)
    def test_viewer_never_uses_tk_activation_or_mouse_input(self):
        source=(Path(__file__).resolve().parents[1]/'tools/desktop_preview.py').read_text(encoding='utf-8')
        self.assertNotIn('deiconify(',source);self.assertNotIn('focus_force(',source);self.assertNotIn('SetForegroundWindow',source)
        self.assertNotIn('user.ShowWindow(',source)
        self.assertIn('CreateWindowExW(0x08000080',source)
        self.assertIn('0x08cf0000',source)
        self.assertIn('if message==0x21:return 4',source)
        self.assertIn('W.HWND(1)',source)
        self.assertIn("(path/'stop').touch()",source)

if __name__=='__main__':unittest.main()
