"""Read the selected X11 root pixels; never inject input or change the desktop."""
import ctypes as c
import struct
import zlib
from pathlib import Path


class Image(c.Structure):
    _fields_ = [('width',c.c_int),('height',c.c_int),('xoffset',c.c_int),('format',c.c_int),
                ('data',c.c_void_p),('byte_order',c.c_int),('bitmap_unit',c.c_int),
                ('bitmap_bit_order',c.c_int),('bitmap_pad',c.c_int),('depth',c.c_int),
                ('bytes_per_line',c.c_int),('bits_per_pixel',c.c_int),
                ('red_mask',c.c_ulong),('green_mask',c.c_ulong),('blue_mask',c.c_ulong)]


def create_test_background(x, connection, width, height):
    x.XCreateSimpleWindow.argtypes = [c.c_void_p,c.c_ulong,c.c_int,c.c_int,c.c_uint,c.c_uint,c.c_uint,c.c_ulong,c.c_ulong]
    x.XCreateSimpleWindow.restype = c.c_ulong
    x.XInternAtom.argtypes = [c.c_void_p,c.c_char_p,c.c_int]
    x.XInternAtom.restype = c.c_ulong
    x.XChangeProperty.argtypes = [c.c_void_p,c.c_ulong,c.c_ulong,c.c_ulong,c.c_int,c.c_int,c.POINTER(c.c_ubyte),c.c_int]
    x.XMapWindow.argtypes = [c.c_void_p,c.c_ulong]
    x.XLowerWindow.argtypes = [c.c_void_p,c.c_ulong]
    background = x.XCreateSimpleWindow(connection,x.XDefaultRootWindow(connection),0,0,width,height,0,0,0xc4ccd4)
    desktop = c.c_ulong(x.XInternAtom(connection,b'_NET_WM_WINDOW_TYPE_DESKTOP',0))
    role = x.XInternAtom(connection,b'_NET_WM_WINDOW_TYPE',0)
    x.XChangeProperty(connection,background,role,4,32,0,c.cast(c.byref(desktop),c.POINTER(c.c_ubyte)),1)
    x.XMapWindow(connection,background)
    x.XLowerWindow(connection,background)
    x.XSync(connection,0)
    return background


def capture(x, connection):
    x.XDefaultRootWindow.argtypes = [c.c_void_p]
    x.XDefaultRootWindow.restype = c.c_ulong
    x.XGetGeometry.argtypes = [c.c_void_p,c.c_ulong,c.POINTER(c.c_ulong),c.POINTER(c.c_int),
        c.POINTER(c.c_int),c.POINTER(c.c_uint),c.POINTER(c.c_uint),c.POINTER(c.c_uint),c.POINTER(c.c_uint)]
    x.XGetImage.argtypes = [c.c_void_p,c.c_ulong,c.c_int,c.c_int,c.c_uint,c.c_uint,c.c_ulong,c.c_int]
    x.XGetImage.restype = c.c_void_p
    x.XDestroyImage.argtypes = [c.c_void_p]
    root = x.XDefaultRootWindow(connection)
    parent, px, py = c.c_ulong(),c.c_int(),c.c_int()
    width,height,border,depth = c.c_uint(),c.c_uint(),c.c_uint(),c.c_uint()
    if not x.XGetGeometry(connection,root,c.byref(parent),c.byref(px),c.byref(py),
                          c.byref(width),c.byref(height),c.byref(border),c.byref(depth)):
        raise RuntimeError('Cannot query owned desktop geometry')
    pointer = x.XGetImage(connection,root,0,0,width.value,height.value,c.c_ulong(-1).value,2)
    if not pointer:
        raise RuntimeError('Cannot capture owned desktop pixels')
    try:
        image = c.cast(pointer,c.POINTER(Image)).contents
        if (image.bits_per_pixel,image.byte_order,image.red_mask,image.green_mask,image.blue_mask) != (32,0,0xff0000,0xff00,0xff):
            raise RuntimeError('Unsupported capture pixel format')
        rows = []
        for y in range(image.height):
            raw = c.string_at(image.data+y*image.bytes_per_line,image.width*4)
            row = bytearray(image.width*3)
            row[0::3],row[1::3],row[2::3] = raw[2::4],raw[1::4],raw[0::4]
            rows.append(bytes(row))
        return image.width,image.height,b''.join(rows)
    finally:
        x.XDestroyImage(pointer)


def save_png(path, pixels):
    width,height,rgb = pixels
    def chunk(kind,data):
        return struct.pack('!I',len(data))+kind+data+struct.pack('!I',zlib.crc32(kind+data)&0xffffffff)
    scanlines = b''.join(b'\0'+rgb[y*width*3:(y+1)*width*3] for y in range(height))
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('!2I5B',width,height,8,2,0,0,0))
                          +chunk(b'IDAT',zlib.compress(scanlines))+chunk(b'IEND',b''))
