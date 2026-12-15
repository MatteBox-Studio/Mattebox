import ctypes
import argparse
from ctypes import wintypes
import json
import os
from pathlib import Path
from generate_application_info import load_application
import subprocess
import sys
import tempfile
import time
import psutil
from PIL import ImageGrab
from desktop_input_policy import require_interactive_desktop_authorization
from native_gesture_isolation import locked_isolated_entry

parser=argparse.ArgumentParser(description='Real desktop input acceptance; window placement is setup only.')
parser.add_argument('--drag-cycles',type=int,default=40)
parser.add_argument('--drag-profile',choices=('settled','natural','mixed'),default='mixed')
parser.add_argument('--caption-start-y',type=int,default=120)
parser.add_argument('--caption-start-x',type=int,default=20)
parser.add_argument('--caption-size',type=int,nargs=2,metavar=('WIDTH','HEIGHT'))
parser.add_argument('--caption-hover-controls',action='store_true')
parser.add_argument('--drag-distance',choices=('small','large'),default='small')
parser.add_argument('--system-chrome',action='store_true')
for flag in ('dark','resize-window','maximize-window','drag-from-maximized','settings','trace-alpha',
             'continuous-only','dxgi','window-state-matrix','state-probe-only','resize-matrix','drag-caption','show-menu','navigation-width','caption-only','memory-pages','snap-resize-only'):
    parser.add_argument('--'+flag,action='store_true')
args=parser.parse_args()
require_interactive_desktop_authorization()
if not 1<=args.drag_cycles<=500:parser.error('--drag-cycles must be between 1 and 500')
if args.caption_only and not args.drag_caption:parser.error('--caption-only requires --drag-caption')

root = Path(__file__).resolve().parents[2]
product=load_application(root/'dev/config/application.json')['product']
artifacts = root / 'dev/artifacts/widgets'
artifacts.mkdir(parents=True, exist_ok=True)
env = dict(os.environ, QT_PLUGIN_PATH=str(root/'build')+';'+r'C:\Qt\6.11.1\msvc2022_64\plugins', QT_SCALE_FACTOR='1')
env['WIDGETS_UI_SCALE']='100'
env['WIDGETS_THEME']='dark' if '--dark' in sys.argv else 'light'
env['PATH'] = r'C:\Qt\6.11.1\msvc2022_64\bin;' + env['PATH']
if args.system_chrome:env['FRAMELESS_FORCE_SYSTEM_CHROME']='1'
if any(flag in sys.argv for flag in ('--resize-window','--maximize-window','--drag-from-maximized')):
    env['WIDGETS_TRACE_FRAMES']='1';env['QT_FORCE_STDERR_LOGGING']='1'
if '--settings' in sys.argv:
    env['WIDGETS_TRACE_FRAMES']='1';env['QT_FORCE_STDERR_LOGGING']='1'
if '--trace-alpha' in sys.argv:
    env['WIDGETS_VERIFY_FRAME_ALPHA']='1';env['WIDGETS_TRACE_FRAMES']='1';env['QT_FORCE_STDERR_LOGGING']='1'
isolation_parent=None
if not args.show_menu:
    isolation_directory=(root/'build/verification/native-input').resolve()
    isolation_directory.mkdir(parents=True,exist_ok=True)
    isolation_parent=tempfile.TemporaryDirectory(prefix='gesture-',dir=isolation_directory)
    if Path(isolation_parent.name).resolve().parent != isolation_directory:
        raise RuntimeError('Native acceptance temporary directory is outside the intended build directory')
    env['CRF_NATIVE_ISOLATION_BASE']=isolation_parent.name
def cleanup_isolation():
    if not isolation_parent:return
    path=Path(isolation_parent.name)
    if path.is_symlink() or path.resolve().parent != isolation_directory:
        raise RuntimeError('Refusing to clean an unexpected native acceptance directory')
    isolation_parent.cleanup()
frame_log=(artifacts/'frame-timing.log').open('w',encoding='utf-8')
try:
    with locked_isolated_entry(root/'build'/(product+'Acceptance.exe'),env) as command:
        app = subprocess.Popen(command, env=env,stderr=frame_log)
except BaseException:
    frame_log.close()
    cleanup_isolation()
    raise
user = ctypes.windll.user32
user.SetProcessDPIAware()
callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
class KeyboardInput(ctypes.Structure):
    _fields_=[('vk',wintypes.WORD),('scan',wintypes.WORD),('flags',wintypes.DWORD),
              ('time',wintypes.DWORD),('extra',ctypes.c_size_t)]
class MouseInput(ctypes.Structure):
    _fields_=[('dx',wintypes.LONG),('dy',wintypes.LONG),('data',wintypes.DWORD),
              ('flags',wintypes.DWORD),('time',wintypes.DWORD),('extra',ctypes.c_size_t)]
class InputData(ctypes.Union):
    _fields_=[('keyboard',KeyboardInput),('mouse',MouseInput)]
class NativeInput(ctypes.Structure):
    _fields_=[('kind',wintypes.DWORD),('data',InputData)]
def send_input(event):
    assert user.SendInput(1,ctypes.byref(event),ctypes.sizeof(event))==1,'Native input injection failed'
def mouse_button(flags):
    event=NativeInput();event.kind=0;event.data.mouse.flags=flags;send_input(event)
def move_pointer(x,y):
    left,top,width,height=(user.GetSystemMetrics(index) for index in (76,77,78,79))
    event=NativeInput();event.kind=0
    event.data.mouse.dx=round((x-left)*65535/(width-1))
    event.data.mouse.dy=round((y-top)*65535/(height-1))
    event.data.mouse.flags=0xc001
    send_input(event)
def key_press(vk):
    for flags in (0,2):
        event=NativeInput();event.kind=1;event.data.keyboard.vk=vk
        event.data.keyboard.flags=flags;send_input(event)
def pointer_click(x,y):
    move_pointer(x,y);time.sleep(.06);mouse_button(2);time.sleep(.04);mouse_button(4);time.sleep(.08)
handles = []
keep_open = False
def find(hwnd, _):
    pid = wintypes.DWORD()
    user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    title=ctypes.create_unicode_buffer(256)
    user.GetWindowTextW(hwnd,title,len(title))
    if pid.value == app.pid and user.IsWindowVisible(hwnd) and title.value==product:
        handles.append(hwnd)
    return True
try:
    mouse_button(4)
    deadline = time.monotonic() + 15
    while not handles and time.monotonic() < deadline:
        user.EnumWindows(callback_type(find), 0)
        time.sleep(.1)
    assert handles, 'No visible window'
    hwnd = handles[0]
    initial_bounds=wintypes.RECT();user.GetWindowRect(hwnd,ctypes.byref(initial_bounds))
    setup_size=args.caption_size if args.caption_size and args.caption_only else (
        min(initial_bounds.right-initial_bounds.left,user.GetSystemMetrics(0)-40),
        min(initial_bounds.bottom-initial_bounds.top,user.GetSystemMetrics(1)-80))
    user.SetWindowPos(hwnd,-1,args.caption_start_x if args.caption_only else 20,
        args.caption_start_y if args.caption_only else 20,*setup_size,0x0040)
    user.SetForegroundWindow(hwnd)
    time.sleep(.4)
    origin = wintypes.POINT(0, 0)
    user.ClientToScreen(hwnd, ctypes.byref(origin))
    rect = wintypes.RECT()
    user.GetClientRect(hwnd, ctypes.byref(rect))
    def capture():
        return ImageGrab.grab(bbox=(origin.x, origin.y, origin.x+rect.right, origin.y+rect.bottom)).convert('RGB')
    if '--continuous-only' in sys.argv:
        command=[sys.executable,str(root/'dev/tools/capture_resize.py'),'--pid',str(app.pid),
            '--name',('continuous-dark' if '--dark' in sys.argv else 'continuous-light')+('-dxgi' if '--dxgi' in sys.argv else '')]
        if '--dxgi' in sys.argv:command.append('--dxgi')
        subprocess.run(command,check=True)
        raise SystemExit(0)
    initial = capture()
    initial.save(artifacts / 'native-preview.png')
    user.GetDpiForWindow.argtypes=[wintypes.HWND]
    scale = user.GetDpiForWindow(hwnd)/96
    zoom=1.1
    nav_width=48
    title_height=40
    if args.memory_pages:
        def private_working_set():
            class Counters(ctypes.Structure):
                _fields_=[('cb',wintypes.DWORD),('faults',wintypes.DWORD)]+[
                    (name,ctypes.c_size_t) for name in ('peak_ws','ws','peak_paged','paged',
                    'peak_nonpaged','nonpaged','pagefile','peak_pagefile','private','private_ws')
                ]+[('shared_commit',ctypes.c_ulonglong)]
            kernel=ctypes.windll.kernel32;kernel.OpenProcess.restype=wintypes.HANDLE
            handle=kernel.OpenProcess(0x410,False,app.pid)
            try:
                counters=Counters();counters.cb=ctypes.sizeof(counters)
                assert ctypes.windll.psapi.GetProcessMemoryInfo(handle,ctypes.byref(counters),counters.cb)
                return counters.private_ws/1048576
            finally:
                kernel.CloseHandle(handle)
        def selected_row_center(image):
            width=min(image.width,round(64*scale));top=round(title_height*scale)
            scores=[]
            for y in range(top,min(image.height,top+round(260*scale))):
                score=0
                for x in range(round(5*scale),width):
                    red,green,blue=image.getpixel((x,y))
                    if blue-red>18 and blue-green>8:score+=1
                scores.append((score,y))
            peak=max(score for score,_ in scores);assert peak>=round(12*scale),('Selected navigation row not found',peak)
            selected=[y for score,y in scores if score>=peak*.55]
            return round((min(selected)+max(selected))/2)
        first_center=selected_row_center(initial);step=round(40*zoom*scale)
        samples=[];peak=private_working_set()
        for page in range(1,5):
            pointer_click(origin.x+round(24*scale),origin.y+first_center+page*step)
            end=time.monotonic()+1.0
            while time.monotonic()<end:
                value=private_working_set();peak=max(peak,value);time.sleep(.05)
            current=capture();observed=selected_row_center(current)
            assert abs(observed-(first_center+page*step))<=round(5*scale),(page,observed,first_center,step)
            samples.append({'page':page,'private_working_set_MiB':round(private_working_set(),2)})
        pointer_click(origin.x+round(24*scale),origin.y+first_center)
        end=time.monotonic()+32
        while time.monotonic()<end:
            value=private_working_set();peak=max(peak,value);time.sleep(.1)
        report={'pid':app.pid,'acceptance_entry':str(root/'build'/(product+'Acceptance.exe')),'pages':samples,
                'peak_private_working_set_MiB':round(peak,2),
                'idle_32s_private_working_set_MiB':round(private_working_set(),2),
                'client_px':[rect.right,rect.bottom],'dpi_scale':scale,'navigation_step_px':step}
        (artifacts/'source-page-memory.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
        print(json.dumps(report),flush=True)
        raise SystemExit(0)
    if '--navigation-width' in sys.argv:
        from PIL import ImageChops, ImageStat, ImageFilter
        # Track actual content displacement, not a requested splitter size.
        initial=capture()
        box=tuple(round(v*scale) for v in (110,60,240,76))
        # Fractional-DPI translations change ClearType coverage. Compare a
        # low-pass luminance marker; require a bounded error, not exact RGB.
        template=initial.crop(box).convert('L').filter(ImageFilter.GaussianBlur(2))
        def content_shift(image):
            errors=[]
            for offset in range(0,round(340*scale)):
                region=image.crop((box[0]+offset,box[1],box[2]+offset,box[3])).convert('L').filter(ImageFilter.GaussianBlur(2))
                errors.append(sum(ImageStat.Stat(ImageChops.difference(template,region)).mean))
            best=min(range(len(errors)),key=errors.__getitem__)
            assert errors[best]<5,('Content marker not found',errors[best],best,scale,box)
            return best
        def toggle_navigation():
            pointer_click(origin.x+round(24*scale),origin.y+round(62*scale));time.sleep(.2)
        toggle_navigation()
        capture().save(artifacts/'navigation-expanded.png')
        expanded=content_shift(capture());assert expanded>round(100*scale),expanded
        x=origin.x+round(48*scale)+expanded-round(2*scale)
        y=origin.y+round(180*scale)
        move_pointer(x,y);time.sleep(.08);mouse_button(2);time.sleep(.04)
        for step in range(1,11):
            move_pointer(x+round(60*scale*step/10),y);time.sleep(.02)
        mouse_button(4);time.sleep(.2)
        resized=content_shift(capture());assert resized-expanded>round(40*scale),(expanded,resized)
        capture().save(artifacts/'navigation-expanded-resized.png')
        toggle_navigation();assert content_shift(capture())==0
        toggle_navigation();restored=content_shift(capture());assert restored==resized,(restored,resized)
        (artifacts/'navigation-width.json').write_text(json.dumps({
            'input':'Win32 SendInput mouse drag','expanded_shift':expanded,
            'resized_shift':resized,'restored_shift':restored}),encoding='utf-8')
        print('Native navigation drag and collapse/restore passed')
        raise SystemExit(0)
    def native_rect():
        bounds=wintypes.RECT()
        user.GetWindowRect(hwnd,ctypes.byref(bounds))
        return [bounds.left,bounds.top,bounds.right,bounds.bottom]
    if args.snap_resize_only:
        arranged=getattr(user,'IsWindowArranged',None)
        reports=[]
        def sample(label):
            bounds=native_rect()
            shadows=[]
            def collect(candidate,_):
                pid=wintypes.DWORD();user.GetWindowThreadProcessId(candidate,ctypes.byref(pid))
                name=ctypes.create_unicode_buffer(128);user.GetClassNameW(candidate,name,len(name))
                if pid.value==app.pid and name.value=='FramelessNativeShadowWindow':shadows.append([candidate,bool(user.IsWindowVisible(candidate)),hex(user.GetWindowLongW(candidate,-16)&0xffffffff)])
                return True
            user.EnumWindows(callback_type(collect),0)
            result={'phase':label,'bounds':bounds,'arranged':bool(arranged(hwnd)) if arranged else None,
                    'zoomed':bool(user.IsZoomed(hwnd)),'foreground':user.GetForegroundWindow()==hwnd,'shadows':shadows,'shadow_visible':any(item[1] for item in shadows)}
            reports.append(result)
            print(json.dumps(result),flush=True)
            return bounds
        user.SetWindowPos(hwnd,0,180,140,900,650,0x0014);time.sleep(.25)
        normal=sample('normal')
        win=NativeInput();win.kind=1;win.data.keyboard.vk=0x5b;send_input(win)
        key_press(0x25);win.data.keyboard.flags=2;send_input(win);time.sleep(.6)
        snapped=sample('snapped')
        assert arranged and arranged(hwnd),'Windows did not arrange the test window'
        x=(snapped[0]+snapped[2])//2;y=snapped[3]-2
        hit=user.SendMessageW(hwnd,0x84,0,(y<<16)|(x&0xffff));print(json.dumps({'bottom_hit':hit,'point':[x,y]}),flush=True)
        move_pointer(x,y);time.sleep(.1)
        user.WindowFromPoint.argtypes=[wintypes.POINT];user.WindowFromPoint.restype=wintypes.HWND
        pointed=user.WindowFromPoint(wintypes.POINT(x,y));pointed_pid=wintypes.DWORD()
        user.GetWindowThreadProcessId(pointed,ctypes.byref(pointed_pid))
        pointed_class=ctypes.create_unicode_buffer(128);user.GetClassNameW(pointed,pointed_class,len(pointed_class))
        print(json.dumps({'pointer_window':int(pointed or 0),'pointer_pid':pointed_pid.value,'pointer_class':pointed_class.value,'test_pid':app.pid}),flush=True)
        assert pointed_pid.value==app.pid,'Resize pointer is covered by another process'
        mouse_button(2)
        for step in range(1,9):move_pointer(x,y-step*5);time.sleep(.035)
        mouse_button(4);time.sleep(.5);resized=sample('resized')
        assert resized!=snapped,'Bottom-edge resize did not move the test window'
        assert abs((snapped[3]-resized[3])-40)<=8 and resized[:3]==snapped[:3],('Bottom-edge resize restored unexpected bounds',snapped,resized)
        assert not arranged(hwnd),'Resized window remains arranged'
        assert reports[-1]['shadow_visible'],'Shadow did not return after leaving the arranged state'
        x=resized[0]+min(250,(resized[2]-resized[0])//3);y=resized[1]+round(18*scale)
        hit=user.SendMessageW(hwnd,0x84,0,(y<<16)|(x&0xffff));print(json.dumps({'caption_hit':hit,'point':[x,y]}),flush=True)
        move_pointer(x,y);time.sleep(.1);mouse_button(2)
        for step in range(1,9):move_pointer(x+step*8,y+step*5);time.sleep(.035)
        mouse_button(4);time.sleep(.5);moved=sample('moved')
        print(json.dumps({'normal_size':[normal[2]-normal[0],normal[3]-normal[1]],
            'resized_size':[resized[2]-resized[0],resized[3]-resized[1]],
            'moved_size':[moved[2]-moved[0],moved[3]-moved[1]]}),flush=True)
        assert [moved[2]-moved[0],moved[3]-moved[1]]==[resized[2]-resized[0],resized[3]-resized[1]],'Moving restored an old size after resizing'
        raise SystemExit(0)
    drag_samples=[]
    resize_samples=[]
    if '--window-state-matrix' in sys.argv:
        def system_menu_key(vk):
            alt=NativeInput();alt.kind=1;alt.data.keyboard.vk=0xa4;send_input(alt)
            key_press(32);alt.data.keyboard.flags=2;send_input(alt)
            time.sleep(.2);key_press(vk);time.sleep(.3)
        def max_toggle(mode,maximized):
            box=native_rect()
            if mode=='button':
                right=user.GetSystemMetrics(0) if maximized else box[2]
                top=0 if maximized else box[1]
                pointer_click(right-round(55*scale),top+round(20*scale))
            elif mode=='double-click':
                x,y=(400,25) if maximized else (box[0]+300,box[1]+25)
                move_pointer(x,y);time.sleep(.06)
                for _ in range(2):
                    mouse_button(2);time.sleep(.04);mouse_button(4);time.sleep(.06)
            else:system_menu_key(0x52 if maximized else 0x58)
            time.sleep(.3)
        for mode in ('button','double-click','system-menu'):
            user.SetWindowPos(hwnd,0,150,120,1000,650,0x0014);time.sleep(.2)
            normal=native_rect();max_toggle(mode,False)
            assert user.IsZoomed(hwnd),mode+' did not maximize the native window'
            ImageGrab.grab().save(artifacts/('maximized-'+mode+'.png'))
            user.ShowWindow(hwnd,6);time.sleep(.25)
            assert user.IsIconic(hwnd),mode+' did not minimize'
            user.ShowWindow(hwnd,9);time.sleep(.3)
            assert user.IsZoomed(hwnd) and not user.IsIconic(hwnd),mode+' lost maximized state after native restore'
            max_toggle(mode,True);restored=native_rect()
            assert not user.IsZoomed(hwnd),mode+' did not restore'
            assert restored[2]-restored[0]==normal[2]-normal[0],mode+' changed restored width'
            assert restored[3]-restored[1]==normal[3]-normal[1],mode+' changed restored height'
            print(json.dumps({'state_entry':mode,'normal':normal,'restored':restored,'native_minimize_restore':True}),flush=True)
        user.SetWindowPos(hwnd,0,20,20,1880,880,0x0014);time.sleep(.2)
    if '--drag-from-maximized' in sys.argv:
        class Placement(ctypes.Structure):
            _fields_=[('length',wintypes.UINT),('flags',wintypes.UINT),('show',wintypes.UINT),
                ('minimum',wintypes.POINT),('maximum',wintypes.POINT),('normal',wintypes.RECT)]
        def placement():
            value=Placement();value.length=ctypes.sizeof(value);user.GetWindowPlacement(hwnd,ctypes.byref(value))
            r=value.normal
            return {'show':value.show,'normal':[r.left,r.top,r.right,r.bottom]}
        user.SetWindowPos(hwnd,0,150,120,1000,650,0x0014);time.sleep(.3)
        normal=native_rect()
        print(json.dumps({'placement_before':placement()}),flush=True)
        user.PostMessageW(hwnd,0x112,0xf030,0);time.sleep(.5)
        print(json.dumps({'placement_maximized':placement()}),flush=True)
        start=(400,20);move_pointer(*start);time.sleep(.1);mouse_button(2)
        for step in range(1,13):
            move_pointer(start[0]+step*8,start[1]+step*12);time.sleep(.04)
        mouse_button(4);time.sleep(.4)
        restored=native_rect()
        print(json.dumps({'drag_from_maximized':{'normal':normal,'restored':restored,'still_maximized':bool(user.IsZoomed(hwnd))}}),flush=True)
        ImageGrab.grab().save(artifacts/'drag-from-maximized.png')
        assert not user.IsZoomed(hwnd),'Caption drag did not leave maximized state'
        assert abs((restored[2]-restored[0])-(normal[2]-normal[0]))<=2,'Caption drag lost normal width'
        assert abs((restored[3]-restored[1])-(normal[3]-normal[1]))<=2,'Caption drag lost normal height'
        user.SetWindowPos(hwnd,0,20,20,1880,880,0x0014);time.sleep(.3)
    if '--maximize-window' in sys.argv:
        user.PostMessageW(hwnd,0x112,0xF030,0)
        time.sleep(2)
        bounds=native_rect()
        image=ImageGrab.grab(bbox=tuple(bounds)).convert('RGB')
        image.save(artifacts/'maximized-native.png')
        edge=image.getpixel((image.width-40,image.height-80))
        print(json.dumps({'maximized_bounds':bounds,'new_area_pixel':edge}),flush=True)
        assert edge in ((252,252,252),(255,255,255)), 'Maximized native client contains stale/transparent content'
        user.SetForegroundWindow(hwnd)
        def toggle_fullscreen():
            user.SendMessageW(hwnd,0x100,0x7a,1|(0x57<<16))
            user.SendMessageW(hwnd,0x101,0x7a,1|(0x57<<16)|0xc0000000)
            time.sleep(.3)
        toggle_fullscreen()
        fullscreen=native_rect()
        print(json.dumps({'fullscreen_bounds':fullscreen}),flush=True)
        assert fullscreen==[0,0,user.GetSystemMetrics(0),user.GetSystemMetrics(1)], 'Fullscreen exceeds monitor bounds'
        toggle_fullscreen()
        user.PostMessageW(hwnd,0x112,0xF120,0)
        time.sleep(.3)
    if '--state-probe-only' in sys.argv:
        raise SystemExit(0)
    if '--resize-window' in sys.argv:
        original=native_rect()
        edges=((1,1,0),(2,-1,0),(3,0,1),(4,1,1),(5,-1,1),(6,0,-1),(7,1,-1),(8,-1,-1)) if '--resize-matrix' in sys.argv else ((2,-1,0),)
        gestures=[(edge,sx*distance,sy*distance) for edge,sx,sy in edges for distance in (80,-80)]
        for edge,dx,dy in gestures:
            before=native_rect()
            offset=6 if edge in (4,5,7,8) else 2
            start=(before[0]+offset if edge in (1,4,7) else before[2]-offset if edge in (2,5,8) else (before[0]+before[2])//2,
                   before[1]+offset if edge in (3,4,5) else before[3]-offset if edge in (6,7,8) else (before[1]+before[3])//2)
            hit=user.SendMessageW(hwnd,0x84,0,(start[1]<<16)|(start[0]&0xffff))
            print(json.dumps({'resize_hit':hit,'point':start,'maximized':bool(user.IsZoomed(hwnd)),
                'foreground':user.GetForegroundWindow(),'target':hwnd,
                'native_style':hex(user.GetWindowLongW(hwnd,-16)&0xffffffff),
                'under_pointer':user.WindowFromPoint(wintypes.POINT(*start))}),flush=True)
            move_pointer((before[0]+before[2])//2,(before[1]+before[3])//2);time.sleep(.04)
            move_pointer(*start);time.sleep(.08)
            mouse_button(2);time.sleep(.04)
            for step in range(1,9):
                move_pointer(start[0]+round(dx*step/8),start[1]+round(dy*step/8))
                time.sleep(.04)
                bounds=native_rect()
                frame=ImageGrab.grab(bbox=tuple(bounds)).convert('RGB')
                probes=[(7,frame.height-70),(frame.width-7,frame.height-70),(frame.width//2,80),(frame.width//2,frame.height-20)]
                pixels=[frame.getpixel(point) for point in probes]
                resize_samples.append({'edge':edge,'step':step,'input':'SendInput mouse drag',
                    'bounds':bounds,'surface_pixels':pixels})
                print(json.dumps(resize_samples[-1]),flush=True)
                valid=all(pixel in ((255,255,255),(252,252,252)) for pixel in pixels)
                if not valid:frame.save(artifacts/'resize-failure.png')
                assert valid,'A window surface became transparent during native sizing'
            mouse_button(4)
            # Distinct resize gestures must not become a native border double-click.
            time.sleep(user.GetDoubleClickTime()/1000+.05)
            assert native_rect()!=before, 'Native edge resize did not run'
        user.SetWindowPos(hwnd,0,*original[:2],original[2]-original[0],original[3]-original[1],0x0014)
        time.sleep(.2)
    # Native caption tracing is opt-in because it takes control of the cursor;
    # it must be run separately from other desktop work.
    caption_report=artifacts/'caption-drag-samples.jsonl'
    if '--drag-caption' in sys.argv:caption_report.write_text('',encoding='utf-8')
    caption_failures=[]
    for cycle in range(args.drag_cycles if '--drag-caption' in sys.argv else 0):
        dx,dy=((43,27),(-43,-27),(17,-17),(-17,17))[cycle%4]
        before=native_rect()
        if args.drag_distance=='large':
            targets=((82,352),(752,82),(152,422),(652,172))
            target=targets[cycle%4]
            dx,dy=target[0]-before[0],target[1]-before[1]
        grab_x=(220,400,600,280,510)[cycle%5]
        start=(before[0]+round(grab_x*scale),before[1]+round(18*scale))
        move_pointer(*start)
        time.sleep(.08)
        caption_hit=user.SendMessageW(hwnd,0x84,0,(start[1]<<16)|(start[0]&0xffff))
        assert caption_hit==2,('Drag must start on native caption',start,caption_hit)
        mouse_button(2)
        time.sleep(.04)
        steps=24 if args.drag_distance=='large' else 8
        for step in range(1,steps+1):
            move_pointer(start[0]+round(dx*step/steps),start[1]+round(dy*step/steps))
            time.sleep(.016 if args.drag_distance=='large' else .025)
        time.sleep(.08)
        moving=native_rect()
        title_box=(moving[0]+20,moving[1]+10,moving[0]+200,moving[1]+30)
        moving_title=ImageGrab.grab(bbox=title_box).convert('RGB')
        cursor=wintypes.POINT();user.GetCursorPos(ctypes.byref(cursor))
        mouse_button(4)
        released_samples=[]
        release_start=time.perf_counter()
        natural=args.drag_profile=='natural' or (args.drag_profile=='mixed' and cycle%2==1)
        delays=(0,.016,.05,.15,.3,.6,1.,1.5,2.5) if natural else (0,.016,.05,.15,.3)
        title_changed=False
        for delay in delays:
            time.sleep(max(0,delay-(time.perf_counter()-release_start)))
            phase='settle'
            if natural and delay in (.05,.15,.6):
                offsets={.05:(80,65),.15:(-25,95),.6:(135,135)}
                ox,oy=offsets[delay]
                if args.caption_hover_controls:
                    points={.05:(moving[2]-round(55*scale),moving[1]+round(18*scale)),
                            .15:(moving[0]+round(85*scale),moving[1]+round(70*scale)),
                            .6:(moving[0]+round(180*scale),moving[1]+round(18*scale))}
                    move_pointer(*points[delay])
                else:move_pointer(cursor.x+ox,cursor.y+oy)
                phase='released-pointer-motion'
            if delay in (.3,1.5,2.5):
                title_changed|=moving_title!=ImageGrab.grab(bbox=title_box).convert('RGB')
            position=wintypes.POINT();user.GetCursorPos(ctypes.byref(position))
            released_samples.append({'elapsed_ms':(time.perf_counter()-release_start)*1000,
                                     'bounds':native_rect(),'cursor':[position.x,position.y],
                                     'phase':phase,'left_button_down':bool(user.GetAsyncKeyState(1)&0x8000)})
        released=released_samples[-1]['bounds']
        released_title=ImageGrab.grab(bbox=title_box).convert('RGB')
        geometry_changed=any(sample['bounds']!=moving for sample in released_samples)
        title_changed|=moving_title!=released_title
        sample={'cycle':cycle+1,'before':before,'moving':moving,'released':released,
                'samples':released_samples,'dpi':round(96*scale),
                'release_cursor':[cursor.x,cursor.y], 'title_pixels_changed':title_changed,
                'profile':'natural' if natural else 'settled','grab_x':grab_x,
                'drag_distance':args.drag_distance,'requested_delta':[dx,dy],
                'caption_hit':caption_hit}
        drag_samples.append(sample)
        with caption_report.open('a',encoding='utf-8') as stream:
            stream.write(json.dumps(sample)+'\n')
        print(json.dumps(drag_samples[-1]),flush=True)
        if geometry_changed or title_changed or moving[:2]==before[:2] or any(s['left_button_down'] and s['elapsed_ms']>=150 for s in released_samples):
            caption_failures.append(cycle+1)
            if len(caption_failures)<=4:
                moving_title.save(artifacts/f'caption-{cycle+1}-before-release.png')
                released_title.save(artifacts/f'caption-{cycle+1}-after-release.png')
    assert not caption_failures, 'Caption release mismatches: '+str(caption_failures)
    if '--caption-only' in sys.argv:
        print(json.dumps({'caption_cycles':len(drag_samples),'failures':caption_failures}))
        raise SystemExit(0)
    user.SetWindowPos(hwnd,0,20,20,0,0,0x0001|0x0014)
    time.sleep(.2)
    origin=wintypes.POINT(0,0)
    user.ClientToScreen(hwnd,ctypes.byref(origin))
    print(json.dumps({'drag_samples':drag_samples,'client_origin_after_drag':[origin.x,origin.y],'window_after_drag':native_rect()}),flush=True)
    user.SetCursorPos(origin.x+round(100*scale),origin.y+round(560*scale))
    user.mouse_event(2,0,0,0,0)
    for step in range(1,9):
        user.SetCursorPos(origin.x+round((100+400*step/8)*scale),origin.y+round((560-180*step/8)*scale))
        time.sleep(.03)
    capture().save(artifacts/'selection-band-preview.png')
    user.mouse_event(4,0,0,0,0)
    time.sleep(.1)
    def pixel(image, x, y):
        return image.getpixel((round((x*zoom+nav_width)*scale), round((y*zoom+title_height)*scale)))
    # Keep the selection probe in the blank gutter, outside the compact tick.
    selection_probe_x=24
    scan_x=round((selection_probe_x*zoom+nav_width)*scale)
    selected_ys=[y for y in range(initial.height) if initial.getpixel((scan_x,y))==(234,243,253)]
    assert selected_ys, 'Initial selected row missing'
    selected_y=((min(selected_ys)+max(selected_ys))/2/scale-title_height)/zoom
    first_y=selected_y-2*61
    def click(x, y):
        pointer_click(origin.x+round((x*zoom+nav_width)*scale), origin.y+round((y*zoom+title_height)*scale))
    def click_theme():
        pointer_click(origin.x+rect.right-round((6+32*4.5+13+5)*scale),origin.y+round(20*scale))
    def visible_popups():
        found=[]
        def inspect(window,_):
            owner=wintypes.DWORD();user.GetWindowThreadProcessId(window,ctypes.byref(owner))
            name=ctypes.create_unicode_buffer(256);user.GetClassNameW(window,name,256)
            if owner.value==app.pid and user.IsWindowVisible(window) and 'Popup' in name.value:
                found.append(window)
            return True
        user.EnumWindows(callback_type(inspect),0)
        return found
    for _ in range(3):
        click(24,23)
        if not visible_popups():
            capture().save(artifacts/'popup-trigger-failure.png')
            pointer=wintypes.POINT();user.GetCursorPos(ctypes.byref(pointer))
            print(json.dumps({'popup_probe_pointer':[pointer.x,pointer.y],
                'under_pointer':user.WindowFromPoint(pointer),'foreground':user.GetForegroundWindow(),
                'target':hwnd,'target_bounds':native_rect()}),flush=True)
        assert visible_popups(),'Apps trigger did not open a native popup'
        capture().save(artifacts/'trigger-menu-open.png')
        click(24,23)
        assert not visible_popups(),'Repeated trigger press reopened the popup'
    capture().save(artifacts/'trigger-menu-closed.png')
    click(300,selected_y)
    user.mouse_event(8,0,0,0,0);user.mouse_event(16,0,0,0,0);time.sleep(.2)
    capture().save(artifacts / 'menu-preview.png')
    if '--show-menu' in sys.argv:
        keep_open = True
        print(json.dumps({'pid': app.pid, 'menu_preview': str(artifacts / 'menu-preview.png')}))
        raise SystemExit(0)
    # An outside click dismisses a popup; a subsequent click selects the row.
    click(300,first_y)
    click(300,first_y)
    selected = capture()
    assert pixel(selected, selection_probe_x, first_y) == (234, 243, 253), 'Row selection failed'
    assert pixel(selected, selection_probe_x, selected_y) == (255, 255, 255), 'Old row remained selected'
    user.keybd_event(0x2e,0,0,0);user.keybd_event(0x2e,0,2,0);time.sleep(.2)
    deleted = capture()
    assert pixel(deleted, selection_probe_x, first_y) == (255, 255, 255), 'Delete failed to clear selection'
    before_theme=psutil.Process(app.pid).memory_full_info().private
    click_theme()
    peak=before_theme
    end=time.monotonic()+.6
    painted=False
    while time.monotonic()<end:
        peak=max(peak,psutil.Process(app.pid).memory_full_info().private)
        if not painted:
            capture().save(artifacts/'theme-transition.png')
            painted=True
        time.sleep(.05)
    dark=capture()
    dark.save(artifacts/'dark-preview.png')
    assert pixel(dark,600,30)==(32,32,32),'Theme action did not apply dark palette'
    assert pixel(dark,600,550)==(41,41,41),'Table viewport retained a light background'
    cycles=[]
    for _ in range(4):
        click_theme()
        time.sleep(.6)
        cycles.append(round(psutil.Process(app.pid).memory_full_info().private/1048576,2))
        print(json.dumps({'cycle':len(cycles),'background':pixel(capture(),600,30),'bounds':native_rect()}),flush=True)
    capture().save(artifacts/'theme-reentry-preview.png')
    assert pixel(capture(),600,30)==(32,32,32),'Theme reentry did not end in the expected mode'
    memory = psutil.Process(app.pid).memory_full_info()
    result = {'pid': app.pid, 'client_size': [rect.right, rect.bottom], 'selection': True,
              'caption_drag_release':drag_samples,
              'live_resize':resize_samples,
              'delete': True, 'private_MiB': round(memory.private / 1048576, 2),
              'working_set_MiB': round(memory.rss / 1048576, 2),
              'theme_private_before_MiB':round(before_theme/1048576,2),
              'theme_peak_private_MiB':round(peak/1048576,2),'theme_cycles_private_MiB':cycles,'theme':True}
    if '--settings' in sys.argv:
        def root_click(x,y):
            pointer_click(origin.x+round(x*scale),origin.y+round(y*scale))
        root_click(24,152)
        capture().save(artifacts/'settings-preview.png')
        def control_wheel(delta):
            x,y=origin.x+round(600*scale),origin.y+round(300*scale)
            user.SetCursorPos(x,y)
            held=bool(user.GetAsyncKeyState(0x11)&0x8000)
            if not held:
                event=NativeInput();event.kind=1;event.data.keyboard=KeyboardInput(0xa2,0x1d,0,0,0)
                send_input(event);time.sleep(.1)
            print(json.dumps({'ctrl_async':bool(user.GetAsyncKeyState(0x11)&0x8000)}),flush=True)
            try:
                event=NativeInput();event.kind=0;event.data.mouse=MouseInput(0,0,delta&0xffffffff,0x0800,0,0)
                send_input(event);time.sleep(.2)
            finally:
                if not held:
                    event=NativeInput();event.kind=1;event.data.keyboard=KeyboardInput(0xa2,0x1d,2,0,0);send_input(event)
            time.sleep(.15)
        control_wheel(120)
        capture().save(artifacts/'settings-scaled-preview.png')
        assert 'widgets-scale percent=107' in (artifacts/'frame-timing.log').read_text(encoding='utf-8'), 'Ctrl-wheel did not use the shared scale entry'
        control_wheel(-120)
        root_click(24,108)
        page_cycles=[]
        for _ in range(4):
            root_click(24,152);root_click(24,108)
            page_cycles.append(round(psutil.Process(app.pid).memory_full_info().private/1048576,2))
        result['navigation_and_ctrl_wheel']=True;result['page_cycles_private_MiB']=page_cycles
        result['ctrl_wheel_input']='Win32 SendInput, left Ctrl and wheel'
    user.SetWindowPos(hwnd,0,20,20,900,430,0x0014)
    time.sleep(.3)
    user.GetClientRect(hwnd,ctypes.byref(rect))
    idle_scroll=capture()
    idle_scroll.save(artifacts/'small-dark-preview.png')
    # Stay inside the scrollbar trigger, not the native outer resize edge.
    user.SetCursorPos(origin.x+rect.right-11,origin.y+rect.bottom//2)
    time.sleep(.5)
    hover_scroll=capture()
    hover_scroll.save(artifacts/'scroll-hover-preview.png')
    assert hover_scroll.getpixel((rect.right-6,rect.bottom//2))!=idle_scroll.getpixel((rect.right-6,rect.bottom//2)), 'Scrollbar did not appear in its trigger region'
    user.SetCursorPos(origin.x+rect.right//2,origin.y+80)
    time.sleep(.6)
    faded_scroll=capture()
    assert faded_scroll.getpixel((rect.right-6,rect.bottom//2))==idle_scroll.getpixel((rect.right-6,rect.bottom//2)), 'Scrollbar did not disappear after leaving its trigger'
    result['overlay_scrollbar_hover_and_fade']=True
    result['small_client_px']=[rect.right,rect.bottom]
    (artifacts / 'verification.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result))
finally:
    try:
        mouse_button(4)
        if handles and not keep_open:user.PostMessageW(handles[0], 0x10, 0, 0)
    finally:
        try:
            if not keep_open:
                try:app.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    app.terminate()
                    try:app.wait(timeout=5)
                    except subprocess.TimeoutExpired:app.kill();app.wait(timeout=5)
        finally:
            frame_log.close()
            cleanup_isolation()
