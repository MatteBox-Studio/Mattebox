"""Development-only baseline for the cost of an otherwise empty DComp device."""
import ctypes as c
import json
from pathlib import Path
import uuid
from ctypes import wintypes as w
from PIL import Image


class Guid(c.Structure):
    _fields_ = [("data", c.c_ubyte * 16)]

    def __init__(self, text):
        super().__init__((c.c_ubyte * 16).from_buffer_copy(uuid.UUID(text).bytes_le))


class Counters(c.Structure):
    _fields_ = [("cb", w.DWORD), ("faults", w.DWORD)] + [
        (name, c.c_size_t) for name in (
            "peak_ws", "ws", "peak_paged", "paged", "peak_nonpaged", "nonpaged",
            "pagefile", "peak_pagefile", "private", "private_ws")
    ] + [("shared_commit", c.c_uint64)]


class Point(c.Structure):
    _fields_ = [("x", w.LONG), ("y", w.LONG)]


class Matrix(c.Structure):
    _fields_ = [("m11", c.c_float), ("m12", c.c_float), ("m21", c.c_float),
                ("m22", c.c_float), ("dx", c.c_float), ("dy", c.c_float)]


class Box(c.Structure):
    _fields_ = [(name, c.c_uint) for name in ("left", "top", "front", "right", "bottom", "back")]


class VideoMemoryInfo(c.Structure):
    _fields_ = [(name, c.c_uint64) for name in
                ("budget", "current_usage", "available_reservation", "current_reservation")]


psapi = c.WinDLL("psapi", use_last_error=True)
kernel = c.WinDLL("kernel32", use_last_error=True)
kernel.GetCurrentProcess.restype = w.HANDLE
psapi.GetProcessMemoryInfo.argtypes = [w.HANDLE, c.c_void_p, w.DWORD]


def sample(stage):
    counters = Counters()
    counters.cb = c.sizeof(counters)
    if not psapi.GetProcessMemoryInfo(kernel.GetCurrentProcess(), c.byref(counters), counters.cb):
        raise OSError(c.get_last_error())
    return {"stage": stage, "private_commit": counters.private,
            "private_working_set": counters.private_ws, "working_set": counters.ws}


def vtable_call(obj, index, result, *args):
    table = c.cast(obj, c.POINTER(c.POINTER(c.c_void_p))).contents
    types = [c.c_void_p] + [typ for typ, _ in args]
    return c.WINFUNCTYPE(result, *types)(table[index])(obj, *(val for _, val in args))


d3d = c.WinDLL("d3d11")
dcomp = c.WinDLL("dcomp")
d3d.D3D11CreateDevice.argtypes = [c.c_void_p, c.c_uint, c.c_void_p, c.c_uint,
    c.c_void_p, c.c_uint, c.c_uint, c.POINTER(c.c_void_p), c.POINTER(c.c_uint), c.POINTER(c.c_void_p)]
d3d.D3D11CreateDevice.restype = c.c_long
dcomp.DCompositionCreateDevice.argtypes = [c.c_void_p, c.POINTER(Guid), c.POINTER(c.c_void_p)]
dcomp.DCompositionCreateDevice.restype = c.c_long

samples = [sample("libraries_loaded")]
device, context, dxgi, composition = (c.c_void_p() for _ in range(4))
level = c.c_uint()
hr = d3d.D3D11CreateDevice(None, 1, None, 0x20, None, 0, 7,
    c.byref(device), c.byref(level), c.byref(context))
if hr < 0:
    raise OSError(f"D3D11CreateDevice failed: {hr & 0xffffffff:08x}")
samples.append(sample("d3d11_device"))
iid_dxgi = Guid("54ec77fa-1377-44e6-8c32-88fd5f44c84c")
hr = vtable_call(device, 0, c.c_long, (c.POINTER(Guid), c.byref(iid_dxgi)),
                 (c.POINTER(c.c_void_p), c.byref(dxgi)))
if hr < 0:
    raise OSError(f"QueryInterface failed: {hr & 0xffffffff:08x}")
adapter, adapter3 = c.c_void_p(), c.c_void_p()
hr = vtable_call(dxgi, 7, c.c_long, (c.POINTER(c.c_void_p), c.byref(adapter)))
if hr >= 0:
    iid_adapter3 = Guid("645967a4-1392-4310-a798-8053ce3e93fd")
    vtable_call(adapter, 0, c.c_long, (c.POINTER(Guid), c.byref(iid_adapter3)),
                (c.POINTER(c.c_void_p), c.byref(adapter3)))


def measured(stage):
    value = sample(stage)
    if adapter3:
        for name, segment in (("local", 0), ("nonlocal", 1)):
            info = VideoMemoryInfo()
            status = vtable_call(adapter3, 14, c.c_long, (c.c_uint, 0), (c.c_int, segment),
                                 (c.POINTER(VideoMemoryInfo), c.byref(info)))
            if status >= 0:
                value[f"gpu_{name}_usage"] = info.current_usage
    return value


samples.append(measured("graphics_device"))
iid_comp = Guid("c37ea93a-e7aa-450d-b16f-9746cb0407f3")
hr = dcomp.DCompositionCreateDevice(dxgi, c.byref(iid_comp), c.byref(composition))
if hr < 0:
    raise OSError(f"DCompositionCreateDevice failed: {hr & 0xffffffff:08x}")
samples.append(measured("dcomp_device"))
user = c.WinDLL("user32", use_last_error=True)
user.CreateWindowExW.argtypes = [w.DWORD, w.LPCWSTR, w.LPCWSTR, w.DWORD,
    c.c_int, c.c_int, c.c_int, c.c_int, w.HWND, w.HMENU, w.HINSTANCE, c.c_void_p]
user.CreateWindowExW.restype = w.HWND
user.DestroyWindow.argtypes = [w.HWND]
hwnd = user.CreateWindowExW(0x00200000, "STATIC", "", 0x80000000,
                            0, 0, 1200, 900, None, None, None, None)
if not hwnd:
    raise OSError(c.get_last_error())


def invoke(obj, index, *args):
    status = vtable_call(obj, index, c.c_long, *args)
    if status < 0:
        raise OSError(f"COM method {index} failed: {status & 0xffffffff:08x}")


target, root = c.c_void_p(), c.c_void_p()
invoke(composition, 6, (w.HWND, hwnd), (w.BOOL, False), (c.POINTER(c.c_void_p), c.byref(target)))
invoke(composition, 7, (c.POINTER(c.c_void_p), c.byref(root)))
invoke(target, 3, (c.c_void_p, root))
visuals, surfaces = [], []
iid_surface = Guid("cafcb56c-6ac3-4889-bf47-9e23bbd260ec")
iid_texture = Guid("6f15aaf2-d208-4e89-9ab4-489535d34f9c")
source = Image.open(Path(__file__).resolve().parents[2] / "ui_runtime/resources/window_shadow.png").convert("RGBA")
def border_for_line(horizontal):
    length = source.width if horizontal else source.height
    alpha = [source.getpixel((i, source.height // 2) if horizontal else (source.width // 2, i))[3]
             for i in range(length)]
    threshold = max(3, int(max(alpha) * .98 + .5))
    left = next((i for i, a in enumerate(alpha) if a >= threshold), -1)
    right = next((i for i, a in enumerate(reversed(alpha)) if a >= threshold), -1)
    return max(left, right) + 1 if left >= 0 and right >= 0 and left + right < length else 0
border = min((min(source.size) - 1) // 2,
             max(1, max(border_for_line(True), border_for_line(False)) or min(source.size) // 3))
xs = (0, border, source.width - border, source.width)
ys = (0, border, source.height - border, source.height)
dimensions = [(xs[col + 1] - xs[col], ys[row + 1] - ys[row])
              for row in range(3) for col in range(3)]
samples.append(measured("source_loaded"))
for index, (width, height) in enumerate(dimensions):
    row, col = divmod(index, 3)
    pixels = bytearray()
    for red, green, blue, alpha in source.crop((xs[col], ys[row], xs[col + 1], ys[row + 1])).getdata():
        pixels.extend(((blue * alpha + 127) // 255, (green * alpha + 127) // 255,
                       (red * alpha + 127) // 255, alpha))
    surface, visual, draw = c.c_void_p(), c.c_void_p(), c.c_void_p()
    invoke(composition, 8, (c.c_uint, width), (c.c_uint, height),
           (c.c_int, 87), (c.c_int, 1), (c.POINTER(c.c_void_p), c.byref(surface)))
    point = Point()
    invoke(surface, 3, (c.c_void_p, None), (c.POINTER(Guid), c.byref(iid_surface)),
           (c.POINTER(c.c_void_p), c.byref(draw)), (c.POINTER(Point), c.byref(point)))
    texture = c.c_void_p()
    invoke(draw, 0, (c.POINTER(Guid), c.byref(iid_texture)), (c.POINTER(c.c_void_p), c.byref(texture)))
    box = Box(point.x, point.y, 0, point.x + width, point.y + height, 1)
    data = (c.c_ubyte * len(pixels)).from_buffer(pixels)
    vtable_call(context, 48, None, (c.c_void_p, texture), (c.c_uint, 0),
                (c.POINTER(Box), c.byref(box)), (c.c_void_p, c.cast(data, c.c_void_p)),
                (c.c_uint, width * 4), (c.c_uint, len(pixels)))
    vtable_call(texture, 2, c.c_ulong)
    invoke(surface, 4)
    vtable_call(draw, 2, c.c_ulong)
    invoke(composition, 7, (c.POINTER(c.c_void_p), c.byref(visual)))
    invoke(visual, 11, (c.c_int, 0))
    invoke(visual, 15, (c.c_void_p, surface))
    invoke(root, 16, (c.c_void_p, visual), (w.BOOL, True), (c.c_void_p, None))
    surfaces.append(surface)
    visuals.append(visual)
samples.append(measured("nine_surfaces"))
for width, height in ((1200, 900), (1600, 1100), (1200, 900)):
    widths, heights = (72, width - 144, 72), (72, height - 144, 72)
    for index, visual in enumerate(visuals):
        row, col = divmod(index, 3)
        srcw, srch = dimensions[index]
        matrix = Matrix(widths[col] / srcw, 0, 0, heights[row] / srch,
                        sum(widths[:col]), sum(heights[:row]))
        invoke(visual, 8, (c.POINTER(Matrix), c.byref(matrix)))
    invoke(composition, 3)
    invoke(composition, 4)
    samples.append(measured(f"commit_{width}x{height}"))
for obj in (*visuals, *surfaces, root, target, composition, adapter3, adapter, dxgi, context, device):
    if not obj:
        continue
    vtable_call(obj, 2, c.c_ulong)
user.DestroyWindow(hwnd)
samples.append(sample("released"))
print(json.dumps({"bits": c.sizeof(c.c_void_p) * 8, "feature_level": level.value,
                  "source_size": source.size, "source_border": border, "samples": samples}))
