"""Password rotation is local, product-bound, loss-safe and never a client preference."""
from pathlib import Path
import sys
import tempfile
import unittest
import json

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from full_package_password import password_record,read_password,seal_header


class Store:
    def __init__(self):self.values={}
    def get(self,name):return self.values.get(name)
    def put(self,name,value):self.values[name]=value


class PasswordTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.store=Store()

    def test_initial_secret_is_private_and_stable_without_a_repo_password_file(self):
        first=password_record(self.root,'Sample',store=self.store)
        self.assertRegex(first.revision,'^1-[a-f0-9]{32}$')
        self.assertEqual(password_record(self.root,'Sample',store=self.store),first)
        self.assertFalse((self.root/'dev/private/full_package_password.txt').exists())
        self.assertNotIn(first.password,repr(first));self.assertNotIn(first.password,seal_header(first))
        self.assertNotIn(first.password,self.store.get('full-package-state').decode())

    def test_exact_utf8_override_rotates_once_and_does_not_trim_spaces_or_quotes(self):
        first=password_record(self.root,'Sample',store=self.store)
        path=self.root/'dev/private/full_package_password.txt';path.parent.mkdir(parents=True)
        expected=' leading "quote" \\ \u6d4b\u8bd5 '
        path.write_text(expected+'\r\n',encoding='utf-8',newline='')
        second=password_record(self.root,'Sample',store=self.store)
        self.assertEqual(second.password,expected);self.assertRegex(second.revision,'^2-[a-f0-9]{32}$')
        self.assertNotEqual(second.fingerprint,first.fingerprint)
        self.assertEqual(password_record(self.root,'Sample',store=self.store),second)
        path.unlink();self.assertEqual(password_record(self.root,'Sample',store=self.store),second)

    def test_missing_secret_and_foreign_or_corrupt_state_never_generate_a_replacement(self):
        password_record(self.root,'Sample',store=self.store)
        del self.store.values['full-package-password']
        with self.assertRaisesRegex(ValueError,'refusing silent replacement'):password_record(self.root,'Sample',store=self.store)
        self.store.values['full-package-state']=json.dumps(dict(schema=1,product='Other',counter=3,sha256='a'*64)).encode()
        with self.assertRaisesRegex(ValueError,'refusing silent reset'):password_record(self.root,'Sample',store=self.store)

    def test_multiple_lines_and_invalid_utf8_are_rejected_without_rewriting_them(self):
        path=self.root/'password.txt'
        for raw in (b'a\nb\n',b'\xff',b'',b'a\n\n',b'a\0b',b'x'*1031):
            path.write_bytes(raw)
            with self.assertRaises(ValueError):read_password(path)
            self.assertEqual(path.read_bytes(),raw)


if __name__=='__main__':unittest.main()
