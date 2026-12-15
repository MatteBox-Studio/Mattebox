"""Bounded read-only X11 capture for the task-owned desktop preview."""
import ctypes as C
import ctypes.util
from pathlib import Path
import struct
import threading
import zlib

class Image(C.Structure):
    _fields_=[('width',C.c_int),('height',C.c_int),('xoffset',C.c_int),('format',C.c_int),('data',C.c_void_p),
              ('byte_order',C.c_int),('bitmap_unit',C.c_int),('bitmap_bit_order',C.c_int),('bitmap_pad',C.c_int),
              ('depth',C.c_int),('bytes_per_line',C.c_int),('bits_per_pixel',C.c_int),
              ('red_mask',C.c_ulong),('green_mask',C.c_ulong),('blue_mask',C.c_ulong)]

def png(width,height,raw,stride):
    if not 0<width<=4096 or not 0<height<=2160 or stride<width*4:raise ValueError('Unbounded desktop frame')
    rows=bytearray(height*(width*3+1))
    for y in range(height):
        row=raw[y*stride:y*stride+width*4];start=y*(width*3+1)+1
        rows[start:start+width*3:3]=row[2::4];rows[start+1:start+width*3:3]=row[1::4];rows[start+2:start+width*3:3]=row[0::4]
    def chunk(kind,data):return struct.pack('!I',len(data))+kind+data+struct.pack('!I',zlib.crc32(kind+data))
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('!IIBBBBB',width,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(rows,1))+chunk(b'IEND',b'')

class DesktopCapture:
    def __init__(self,display,directory):
        self.stop=threading.Event();self.error=None
        self.thread=threading.Thread(target=self.run,args=(display,Path(directory)),daemon=True);self.thread.start()
    def run(self,display,directory):
        x=C.CDLL(ctypes.util.find_library('X11'));connection=None
        x.XOpenDisplay.argtypes=[C.c_char_p];x.XOpenDisplay.restype=C.c_void_p
        x.XDefaultRootWindow.argtypes=[C.c_void_p];x.XDefaultRootWindow.restype=C.c_ulong
        x.XGetGeometry.argtypes=[C.c_void_p,C.c_ulong,C.POINTER(C.c_ulong),C.POINTER(C.c_int),C.POINTER(C.c_int),C.POINTER(C.c_uint),C.POINTER(C.c_uint),C.POINTER(C.c_uint),C.POINTER(C.c_uint)]
        x.XGetImage.argtypes=[C.c_void_p,C.c_ulong,C.c_int,C.c_int,C.c_uint,C.c_uint,C.c_ulong,C.c_int];x.XGetImage.restype=C.POINTER(Image)
        x.XDestroyImage.argtypes=[C.POINTER(Image)];x.XCloseDisplay.argtypes=[C.c_void_p]
        try:
            connection=x.XOpenDisplay(display.encode('ascii'))
            if not connection:raise RuntimeError('Cannot open owned capture display')
            root=x.XDefaultRootWindow(connection);parent=C.c_ulong();px=C.c_int();py=C.c_int();width=C.c_uint();height=C.c_uint();border=C.c_uint();depth=C.c_uint()
            if not x.XGetGeometry(connection,root,C.byref(parent),C.byref(px),C.byref(py),C.byref(width),C.byref(height),C.byref(border),C.byref(depth)):raise RuntimeError('Missing desktop geometry')
            while not self.stop.is_set():
                frame=x.XGetImage(connection,root,0,0,width,height,C.c_ulong(-1).value,2)
                if not frame:raise RuntimeError('Desktop capture failed')
                try:
                    image=frame.contents
                    if image.bits_per_pixel!=32 or image.byte_order!=0 or image.red_mask!=0xff0000:raise RuntimeError('Unsupported desktop pixel layout')
                    data=png(image.width,image.height,C.string_at(image.data,image.bytes_per_line*image.height),image.bytes_per_line)
                finally:x.XDestroyImage(frame)
                try:
                    temporary=directory/'frame.next';temporary.write_bytes(data);temporary.replace(directory/'frame.png')
                except PermissionError:pass
                self.stop.wait(.25)
        except BaseException as error:self.error=error
        finally:
            if connection:x.XCloseDisplay(connection)
    def close(self):
        self.stop.set();self.thread.join(timeout=5)
        if self.thread.is_alive():raise RuntimeError('Desktop capture did not retire')
        if self.error:raise RuntimeError('Desktop preview failed: '+str(self.error))
