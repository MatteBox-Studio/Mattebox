"""Per-product publisher secrets: OS credential storage only, never a repo file."""
import base64
import ctypes
from ctypes import wintypes
import hashlib
import os
import re
import shutil
import subprocess


class Credential(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME), ('CredentialBlobSize', wintypes.DWORD),
                ('CredentialBlob', ctypes.POINTER(wintypes.BYTE)), ('Persist', wintypes.DWORD),
                ('AttributeCount', wintypes.DWORD), ('Attributes', ctypes.c_void_p),
                ('TargetAlias', wintypes.LPWSTR), ('UserName', wintypes.LPWSTR)]


class PublisherSecrets:
    def __init__(self, product):
        if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,63}', product):
            raise ValueError('Invalid publisher product ID')
        self.product = product
        self.namespace = 'NativeUpdate/' + product + '/' + hashlib.sha256(product.encode()).hexdigest()[:8]

    def target(self, name):
        if name not in ('signing-key', 'gateway-token', 'candidate-code', 'candidate-pending',
                        'full-package-password','full-package-state'):
            raise ValueError('Unknown publisher secret purpose')
        return self.namespace + '/' + name

    @staticmethod
    def windows_api():
        api = ctypes.WinDLL('Advapi32.dll', use_last_error=True)
        api.CredReadW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(ctypes.POINTER(Credential))]
        api.CredReadW.restype = wintypes.BOOL
        api.CredWriteW.argtypes = [ctypes.POINTER(Credential), wintypes.DWORD]
        api.CredWriteW.restype = wintypes.BOOL
        api.CredFree.argtypes = [ctypes.c_void_p]
        api.CredFree.restype = None
        return api

    def get(self, name):
        target = self.target(name)
        if os.name == 'nt':
            api = self.windows_api(); value = ctypes.POINTER(Credential)()
            if not api.CredReadW(target, 1, 0, ctypes.byref(value)):
                if ctypes.get_last_error() == 1168:
                    return None
                raise ctypes.WinError(ctypes.get_last_error())
            try:
                return ctypes.string_at(value.contents.CredentialBlob, value.contents.CredentialBlobSize)
            finally:
                api.CredFree(value)
        tool = shutil.which('secret-tool')
        if not tool:
            raise RuntimeError('Publisher requires the desktop Secret Service (secret-tool)')
        result = subprocess.run([tool, 'lookup', 'application', self.namespace, 'purpose', name], capture_output=True, check=False)
        if result.returncode == 1:
            return None
        if result.returncode:
            raise RuntimeError('Cannot read publisher Secret Service entry')
        return base64.b64decode(result.stdout.strip(), validate=True)

    def put(self, name, value):
        target = self.target(name)
        if not isinstance(value, bytes) or not value:
            raise ValueError('Publisher secret must be nonempty bytes')
        if os.name == 'nt':
            if len(value) > 2560:
                raise ValueError('Publisher secret exceeds OS credential blob bound')
            api = self.windows_api(); blob = (wintypes.BYTE * len(value)).from_buffer_copy(value)
            entry = Credential(); entry.Type = 1; entry.TargetName = target
            entry.CredentialBlobSize = len(value); entry.CredentialBlob = ctypes.cast(blob, ctypes.POINTER(wintypes.BYTE))
            entry.Persist = 2; entry.UserName = self.product + ' Publisher'
            try:
                if not api.CredWriteW(ctypes.byref(entry), 0):
                    raise ctypes.WinError(ctypes.get_last_error())
            finally:
                ctypes.memset(blob, 0, len(value))
            return
        tool = shutil.which('secret-tool')
        if not tool:
            raise RuntimeError('Publisher requires the desktop Secret Service (secret-tool)')
        result = subprocess.run([tool, 'store', '--label=' + self.product + ' update publisher',
                                 'application', self.namespace, 'purpose', name],
                                input=base64.b64encode(value) + b'\n', capture_output=True, check=False)
        if result.returncode:
            raise RuntimeError('Cannot save publisher Secret Service entry')
