"""Chosen bitmap exports stay transparent, multi-resolution and hash-pinned."""
import hashlib
import json
from pathlib import Path
import struct
import unittest

ROOT=Path(__file__).resolve().parents[2]


class ApplicationIconTests(unittest.TestCase):
    def test_master_and_all_exports_match_the_pinned_manifest(self):
        metadata=json.loads((ROOT/'dev/config/application_icon.json').read_bytes())
        for path,digest in metadata['outputs'].items():
            self.assertEqual(hashlib.sha256((ROOT/path).read_bytes()).hexdigest(),digest,path)
        self.assertEqual(hashlib.sha256((ROOT/metadata['source']).read_bytes()).hexdigest(),metadata['source_sha256'])
        for size in metadata['sizes']:
            path=ROOT/f'ui_runtime/resources/branding/application-{size}.png'
            raw=path.read_bytes();self.assertEqual(raw[:8],b'\x89PNG\r\n\x1a\n')
            self.assertEqual(struct.unpack('>IIBB',raw[16:26]),(size,size,8,6))

    def test_windows_container_includes_every_native_resolution(self):
        raw=(ROOT/'ui_runtime/resources/branding/application.ico').read_bytes()
        reserved,kind,count=struct.unpack('<HHH',raw[:6]);self.assertEqual((reserved,kind),(0,1))
        sizes=set()
        for index in range(count):
            width,height,_,_,_,_,length,offset=struct.unpack('<BBBBHHII',raw[6+16*index:22+16*index])
            self.assertEqual(width,height);sizes.add(width or 256)
            self.assertGreater(length,0);self.assertLessEqual(offset+length,len(raw))
        self.assertEqual(sizes,{16,24,32,48,64,128,256})


if __name__=='__main__':unittest.main()
