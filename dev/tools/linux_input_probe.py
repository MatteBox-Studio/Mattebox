"""Read-only X11 input-device and client input-region diagnostics. No injection."""
import ctypes as c
import ctypes.util
import json
import re
import subprocess
import sys


def inspect():
    x = c.CDLL(ctypes.util.find_library('X11'))
    xi = c.CDLL(ctypes.util.find_library('Xi'))
    shape = c.CDLL(ctypes.util.find_library('Xext'))
    class Device(c.Structure):
        _fields_ = [('id', c.c_int), ('name', c.c_char_p), ('use', c.c_int),
                    ('attachment', c.c_int), ('enabled', c.c_int),
                    ('classes_count', c.c_int), ('classes', c.c_void_p)]
    class Rectangle(c.Structure):
        _fields_ = [('x',c.c_short),('y',c.c_short),('width',c.c_ushort),('height',c.c_ushort)]
    x.XOpenDisplay.argtypes = [c.c_char_p]
    x.XOpenDisplay.restype = c.c_void_p
    x.XCloseDisplay.argtypes = [c.c_void_p]
    x.XFree.argtypes = [c.c_void_p]
    x.XGetGeometry.argtypes = [c.c_void_p,c.c_ulong,c.POINTER(c.c_ulong),c.POINTER(c.c_int),c.POINTER(c.c_int),
                              c.POINTER(c.c_uint),c.POINTER(c.c_uint),c.POINTER(c.c_uint),c.POINTER(c.c_uint)]
    x.XTranslateCoordinates.argtypes = [c.c_void_p,c.c_ulong,c.c_ulong,c.c_int,c.c_int,c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_ulong)]
    xi.XIQueryDevice.argtypes = [c.c_void_p,c.c_int,c.POINTER(c.c_int)]
    xi.XIQueryDevice.restype = c.POINTER(Device)
    xi.XIFreeDeviceInfo.argtypes = [c.POINTER(Device)]
    shape.XShapeGetRectangles.argtypes = [c.c_void_p,c.c_ulong,c.c_int,c.POINTER(c.c_int),c.POINTER(c.c_int)]
    shape.XShapeGetRectangles.restype = c.POINTER(Rectangle)
    display = x.XOpenDisplay(None)
    if not display:
        raise RuntimeError('Cannot open requested display')
    try:
        count = c.c_int()
        devices = xi.XIQueryDevice(display,0,c.byref(count))
        try:
            inventory = [{'id':devices[i].id,'name':devices[i].name.decode(),
                          'enabled':bool(devices[i].enabled),'use':devices[i].use,
                          'attachment':devices[i].attachment} for i in range(count.value)]
        finally:
            xi.XIFreeDeviceInfo(devices)
        clients = subprocess.check_output(['xprop','-root','_NET_CLIENT_LIST'],text=True)
        windows = []
        for identifier in re.findall(r'0x[0-9a-fA-F]+',clients):
            properties = subprocess.check_output(['xprop','-id',identifier,'WM_CLASS','_NET_WM_PID','_MOTIF_WM_HINTS','_GTK_FRAME_EXTENTS'],text=True)
            if '"CRoundedFrame"' not in properties:
                continue
            count, order = c.c_int(), c.c_int()
            rectangles = shape.XShapeGetRectangles(display,int(identifier,16),2,c.byref(count),c.byref(order))
            try:
                regions = [[rectangles[i].x,rectangles[i].y,rectangles[i].width,rectangles[i].height] for i in range(count.value)]
            finally:
                x.XFree(rectangles)
            root, px, py = c.c_ulong(), c.c_int(), c.c_int()
            width, height, border, depth = c.c_uint(), c.c_uint(), c.c_uint(), c.c_uint()
            if not x.XGetGeometry(display,int(identifier,16),c.byref(root),c.byref(px),c.byref(py),
                                  c.byref(width),c.byref(height),c.byref(border),c.byref(depth)):
                raise RuntimeError('Client geometry disappeared')
            windows.append({'id':identifier,'properties':properties,'native_size':[width.value,height.value],
                            'input_rectangles':regions})
            child = c.c_ulong()
            x.XTranslateCoordinates(display,int(identifier,16),root.value,0,0,c.byref(px),c.byref(py),c.byref(child))
            windows[-1]['root_position'] = [px.value,py.value]
        return {'devices':inventory,'windows':windows}
    finally:
        x.XCloseDisplay(display)


if __name__ == '__main__':
    result = inspect()
    print(json.dumps(result,indent=2))
    if '--verify' in sys.argv:
        if not result['windows']:
            raise SystemExit('No real CRoundedFrame client')
        for window in result['windows']:
            match = re.search(r'_GTK_FRAME_EXTENTS\(CARDINAL\) = (\d+), (\d+), (\d+), (\d+)',window['properties'])
            if not match:
                raise SystemExit('Missing custom-frame extents')
            left, right, top, bottom = map(int,match.groups())
            width, height = window['native_size']
            expected = [[left,top,width-left-right,height-top-bottom]]
            if window['input_rectangles'] != expected:
                raise SystemExit(f'Input region does not cover visible client: expected {expected}')
        if '--interactive' in sys.argv:
            for name in ('Xephyr virtual mouse','Xephyr virtual keyboard'):
                if not any(d['name']==name and d['enabled'] and d['attachment'] for d in result['devices']):
                    raise SystemExit(f'Manual input unavailable: {name}')
