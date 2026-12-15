"""Continuously capture real mouse resizing with a reused native screen DIB."""
import argparse
import ctypes
from ctypes import wintypes as W
import json
from pathlib import Path
from generate_application_info import load_application
import threading
import time
import psutil
import subprocess
from PIL import Image
from desktop_input_policy import require_interactive_desktop_authorization

ROOT = Path(__file__).resolve().parents[2]
PRODUCT=load_application(ROOT/'dev/config/application.json')['product']
USER = ctypes.windll.user32
GDI = ctypes.windll.gdi32
USER.SetProcessDPIAware()
USER.GetDC.restype = W.HDC
GDI.CreateCompatibleDC.argtypes = [W.HDC]
GDI.CreateCompatibleDC.restype = W.HDC
GDI.CreateDIBSection.argtypes = [W.HDC, ctypes.c_void_p, W.UINT,
                               ctypes.POINTER(ctypes.c_void_p), W.HANDLE, W.DWORD]
GDI.CreateDIBSection.restype = W.HBITMAP
GDI.SelectObject.argtypes = [W.HDC, W.HGDIOBJ]
GDI.SelectObject.restype = W.HGDIOBJ
GDI.BitBlt.argtypes = [W.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                      W.HDC, ctypes.c_int, ctypes.c_int, W.DWORD]
GDI.DeleteObject.argtypes = [W.HGDIOBJ]
GDI.DeleteDC.argtypes = [W.HDC]
USER.ReleaseDC.argtypes = [W.HWND, W.HDC]


class Header(ctypes.Structure):
    _fields_ = [('size', W.DWORD), ('width', W.LONG), ('height', W.LONG),
                ('planes', W.WORD), ('bits', W.WORD), ('compression', W.DWORD),
                ('image_size', W.DWORD), ('xppm', W.LONG), ('yppm', W.LONG),
                ('colors', W.DWORD), ('important', W.DWORD)]


class Mouse(ctypes.Structure):
    _fields_ = [('x', W.LONG), ('y', W.LONG), ('data', W.DWORD), ('flags', W.DWORD),
                ('time', W.DWORD), ('extra', ctypes.c_size_t)]


class Input(ctypes.Structure):
    _fields_ = [('kind', W.DWORD), ('mouse', Mouse)]


def mouse(flags, x=0, y=0):
    require_interactive_desktop_authorization()
    value = Input();value.mouse.flags = flags
    if flags & 1:
        value.mouse.x = round(x * 65535 / (USER.GetSystemMetrics(0)-1))
        value.mouse.y = round(y * 65535 / (USER.GetSystemMetrics(1)-1))
    if USER.SendInput(1, ctypes.byref(value), ctypes.sizeof(value)) != 1:
        raise RuntimeError('Mouse injection failed')


def bounds(hwnd):
    value = W.RECT()
    if not USER.GetWindowRect(hwnd, ctypes.byref(value)):
        raise RuntimeError('Window disappeared')
    return [value.left, value.top, value.right, value.bottom]


def exercise_resize(hwnd):
    gestures=[]
    def stamp():
        value=ctypes.c_longlong();ctypes.windll.kernel32.QueryPerformanceCounter(ctypes.byref(value))
        return value.value
    try:
        for direction in (-1,1,-1,1):
            rect=bounds(hwnd);start=(rect[2]-2,(rect[1]+rect[3])//2)
            begin=stamp()
            mouse(0x8001,(rect[0]+rect[2])//2,start[1]);time.sleep(.08)
            mouse(0x8001,*start);time.sleep(.08);mouse(2);time.sleep(.04)
            for step in range(1,61):
                mouse(0x8001,start[0]+direction*step*2,start[1]);time.sleep(1/120)
            mouse(4);time.sleep(USER.GetDoubleClickTime()/1000+.05)
            if bounds(hwnd)==rect:
                hit=USER.SendMessageW(hwnd,0x84,0,(start[1]<<16)|(start[0]&0xffff))
                raise RuntimeError(f'Real mouse resize did not execute: bounds={rect}, point={start}, hit={hit}')
            gestures.append({'direction':'shrink' if direction<0 else 'grow',
                             'start_qpc':begin,'end_qpc':stamp(),
                             'before':rect,'after':bounds(hwnd)})
        return gestures
    finally:
        mouse(4)


def main():
    require_interactive_desktop_authorization()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid', type=int, required=True)
    parser.add_argument('--name', default='continuous-resize')
    parser.add_argument('--dxgi',action='store_true',help='Capture presented frames through Desktop Duplication; no screenshot fallback')
    args = parser.parse_args()
    process = psutil.Process(args.pid)
    if Path(process.exe()).resolve() != (ROOT / 'build' / (PRODUCT+'.exe')).resolve():
        raise SystemExit('Refusing to control a different executable')
    output = ROOT / 'dev/artifacts/widgets' / args.name
    output.mkdir(parents=True, exist_ok=True)
    handles = []
    callback = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)

    @callback
    def visit(hwnd, _):
        pid = W.DWORD();USER.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        rect = bounds(hwnd)
        title=ctypes.create_unicode_buffer(256);USER.GetWindowTextW(hwnd,title,len(title))
        if pid.value == args.pid and title.value==PRODUCT and USER.IsWindowVisible(hwnd) and rect[2]-rect[0] > 400:
            handles.append(hwnd)
        return True
    USER.EnumWindows(visit, 0)
    if len(handles) != 1:
        raise SystemExit('Expected exactly one visible main window')
    hwnd = handles[0]
    if USER.IsZoomed(hwnd) or USER.IsIconic(hwnd):
        raise SystemExit('The target must be a visible normal window')
    initial = bounds(hwnd)
    if args.dxgi:
        previous=USER.GetWindowLongW(hwnd,-20)&8
        USER.SetWindowPos(hwnd,-1,0,0,0,0,0x0013);USER.SetForegroundWindow(hwnd)
        recorder=subprocess.Popen([str(ROOT/'build/FrameCapture.exe'),str(args.pid),'10',str(output)],
            stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            ready=recorder.stdout.readline().strip()
            if ready!='READY':raise RuntimeError('Desktop Duplication unavailable: '+recorder.stderr.read())
            gestures=exercise_resize(hwnd)
            text,error=recorder.communicate(timeout=15)
            print(text.strip())
            (output/'gestures.json').write_text(json.dumps(gestures,indent=2),encoding='utf-8')
            frames=[json.loads(line) for line in (output/'frames.jsonl').read_text(encoding='utf-8').splitlines()]
            directions={name:{'frames':0,'bad_frames':0} for name in ('shrink','grow','idle')}
            for frame in frames:
                name=next((g['direction'] for g in gestures if g['start_qpc']<=frame['present_qpc']<=g['end_qpc']),'idle')
                entry=directions[name];entry['frames']+=1
                entry['bad_frames']+=int(frame['bad_background_pixels']*10>frame['background_samples'] or
                                         frame['bad_panel_pixels']*10>frame['panel_samples'])
            (output/'directions.json').write_text(json.dumps(directions,indent=2),encoding='utf-8')
            print(json.dumps(directions))
            if recorder.returncode:raise RuntimeError(error or 'Presented-frame background check failed')
            result=json.loads((output/'result.json').read_text(encoding='utf-8'))
            print(json.dumps(result))
            if result['dropped_frames']:raise RuntimeError('Capture dropped compositor frames; cannot certify absence of short flashes')
            return 0
        finally:
            mouse(4)
            if recorder.poll() is None:recorder.terminate();recorder.wait(timeout=5)
            USER.SetWindowPos(hwnd,-1 if previous else -2,0,0,0,0,0x0013)
    width, height = USER.GetSystemMetrics(0), USER.GetSystemMetrics(1)
    screen = USER.GetDC(0);memory = GDI.CreateCompatibleDC(screen)
    header = Header(ctypes.sizeof(Header), width, -height, 1, 32)
    pointer = ctypes.c_void_p()
    bitmap = GDI.CreateDIBSection(screen, ctypes.byref(header), 0, ctypes.byref(pointer), None, 0)
    if not bitmap:
        raise ctypes.WinError()
    old = GDI.SelectObject(memory, bitmap)
    pixels = (ctypes.c_uint32 * (width*height)).from_address(pointer.value)
    done = threading.Event();samples = [];failures = [];errors = []
    previous_topmost = USER.GetWindowLongW(hwnd, -20) & 8
    try:
        USER.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0013)
        USER.SetForegroundWindow(hwnd);time.sleep(.3)
        def capture(areas=None):
            for l,t,r,b in areas or [(0,0,width,height)]:
                if not GDI.BitBlt(memory,l,t,r-l,b-t,screen,l,t,0x00cc0020):
                    raise ctypes.WinError()
            GDI.GdiFlush()

        capture()
        Image.frombytes('RGB',(width,height),ctypes.string_at(pointer,width*height*4),'raw','BGRX').save(output/'initial.png')
        def color(x, y):
            return pixels[y*width+x] & 0xffffff

        left, top, right, bottom = initial
        background = color(left+8, bottom-80)
        surface_background=color((left+right)//2,bottom-50)
        def record():
            try:
                while not done.is_set():
                    start = time.perf_counter();before = bounds(hwnd)
                    bl,bt,br,bb=before;center=(bl+br)//2
                    areas=[[bl+4,bb-220,bl+14,bb-80],[br-14,bb-220,br-4,bb-80],
                           [center-100,bb-65,center+100,bb-35]]
                    areas=[[max(0,l),max(0,t),min(width,r),min(height,b)] for l,t,r,b in areas]
                    capture(areas);after = bounds(hwnd)
                    # Intersect both native rectangles: motion during capture must
                    # not classify a point outside the new window as a hole.
                    l,t,r,b = max(before[0],after[0]),max(before[1],after[1]),min(before[2],after[2]),min(before[3],after[3])
                    bad = total = 0
                    for area in areas[:2]:
                        x=(area[0]+area[2])//2
                        for y in range(max(area[1],t+250), min(area[3],b-80), 2):
                            if l<=x<r:
                                total += 1;bad += color(x,y) != background
                    panel_bad=panel_total=0
                    area=areas[2]
                    for y in range(area[1],area[3],4):
                        for x in range(area[0],area[2],8):
                            if l<=x<r and t<=y<b:
                                panel_total+=1;panel_bad+=color(x,y)!=surface_background
                    entry = {'time':start,'capture_ms':(time.perf_counter()-start)*1000,
                             'before':before,'after':after,'capture_areas':areas,'bad':bad,'total':total,
                             'panel_bad':panel_bad,'panel_total':panel_total}
                    samples.append(entry)
                    if (total and bad/total > .1) or (panel_total and panel_bad/panel_total>.1):
                        failures.append(entry)
                        if len(failures) <= 4:
                            snapshot=Image.frombytes('RGB',(width,height),ctypes.string_at(pointer,width*height*4),'raw','BGRX')
                            for index,area in enumerate(areas):
                                snapshot.crop(tuple(area)).save(output / ('failure-%d-area-%d.png'%(len(failures),index)))
                    done.wait(max(0,1/120-(time.perf_counter()-start)))
            except Exception as error:
                errors.append(str(error));done.set()
        worker = threading.Thread(target=record)
        worker.start()
        try:
            exercise_resize(hwnd)
        finally:
            mouse(4);done.set();worker.join()
        if errors:
            raise RuntimeError(errors[0])
        gaps = [(b['time']-a['time'])*1000 for a,b in zip(samples,samples[1:])]
        result = {'pid':args.pid,'executable':str(process.exe()),'initial':initial,
                  'background_rgb':hex(background),'frames':len(samples),'bad_frames':len(failures),
                  'surface_rgb':hex(surface_background),'capture_scope':'Continuous background edge strips and lower panel; full initial context saved separately',
                  'mean_capture_ms':sum(s['capture_ms'] for s in samples)/max(1,len(samples)),
                  'max_frame_gap_ms':max(gaps,default=0),'samples':samples}
        (output/'result.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
        print(json.dumps({k:v for k,v in result.items() if k!='samples'}))
        return 1 if failures else 0
    finally:
        USER.SetWindowPos(hwnd,-1 if previous_topmost else -2,0,0,0,0,0x0013)
        GDI.SelectObject(memory,old);GDI.DeleteObject(bitmap);GDI.DeleteDC(memory);USER.ReleaseDC(0,screen)


if __name__ == '__main__':
    raise SystemExit(main())
