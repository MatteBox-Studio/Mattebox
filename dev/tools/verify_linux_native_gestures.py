"""Native gestures only inside a runner-owned, host-input-isolated Xephyr."""
import argparse
import ctypes as c
import ctypes.util
import json
import os
from pathlib import Path
import re
import subprocess
import time

from desktop_reference import _host_input_device_ids
from linux_input_probe import inspect
from x11_desktop_capture import capture, save_png, create_test_background


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', required=True)
    parser.add_argument('--report', required=True)
    parser.add_argument('--sidebar-only', action='store_true')
    args = parser.parse_args()
    display = os.environ.get('DISPLAY', '')
    owner = os.environ.get('WIDGETS_OWNED_XEPHYR_PID', '')
    if not owner.isdecimal() or display != os.environ.get('WIDGETS_OWNED_X11_DISPLAY'):
        raise RuntimeError('Refusing native input outside the owned desktop')
    command = Path('/proc', owner, 'cmdline').read_bytes().split(b'\0')
    if Path(os.fsdecode(command[0])).name != 'Xephyr' or b'-no-host-grab' not in command:
        raise RuntimeError('Owned server identity/grab policy mismatch')
    inventory = inspect()['devices']
    host_ids = _host_input_device_ids(inventory)
    if any(d['enabled'] for d in inventory if d['id'] in host_ids):
        raise RuntimeError('Host input must be disabled before native gestures')
    x = c.CDLL(ctypes.util.find_library('X11'))
    xt = c.CDLL(ctypes.util.find_library('Xtst'))
    x.XOpenDisplay.argtypes = [c.c_char_p]
    x.XOpenDisplay.restype = c.c_void_p
    x.XSync.argtypes = [c.c_void_p, c.c_int]
    x.XCloseDisplay.argtypes = [c.c_void_p]
    x.XMoveResizeWindow.argtypes = [c.c_void_p, c.c_ulong, c.c_int, c.c_int, c.c_uint, c.c_uint]
    xt.XTestFakeMotionEvent.argtypes = [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_ulong]
    xt.XTestFakeButtonEvent.argtypes = [c.c_void_p, c.c_uint, c.c_int, c.c_ulong]
    connection = x.XOpenDisplay(display.encode('ascii'))
    if not connection:
        raise RuntimeError('Cannot open owned display')
    app = Path(args.app).resolve(strict=True)
    report = {'display': display, 'server_pid': int(owner), 'app': str(app),
              'host_input_disabled': True, 'parent_input_modified': False, 'gestures': []}
    child = None
    image_directory = Path(args.report).parent / 'linux-native-pixels'
    image_directory.mkdir(parents=True, exist_ok=True)
    dimensions = capture(x, connection)
    background = create_test_background(x,connection,*dimensions[:2])
    time.sleep(.3)
    baseline = capture(x, connection)
    gray = bytes((196,204,212))
    if sum(baseline[2][i:i+3] == gray for i in range(0,len(baseline[2]),3)) < baseline[0]*baseline[1]*.95:
        x.XCloseDisplay(connection)
        raise RuntimeError('Test background did not appear in desktop capture')
    save_png(image_directory/'before.png', baseline)

    def save_visible_app(name):
        pixels = capture(x, connection)
        changed = sum(pixels[2][i:i+3] != baseline[2][i:i+3] for i in range(0,len(pixels[2]),3))
        save_png(image_directory/name, pixels)
        if changed < 10000:
            raise RuntimeError('Application is absent from desktop capture: '+name)

    def window():
        candidates = [w for w in inspect()['windows']
                      if re.search(r'_NET_WM_PID\(CARDINAL\) = ' + str(child.pid) + r'\b', w['properties'])]
        if len(candidates) != 1:
            raise RuntimeError('Expected exactly one owned main window')
        return candidates[0]

    def motion(point):
        if not xt.XTestFakeMotionEvent(connection, -1, *map(int, point), 0):
            raise RuntimeError('Native motion rejected')
        x.XSync(connection, 0)

    def button(down):
        if not xt.XTestFakeButtonEvent(connection, 1, int(down), 0):
            raise RuntimeError('Native button rejected')
        x.XSync(connection, 0)

    def popup_windows():
        x.XQueryTree.argtypes=[c.c_void_p,c.c_ulong,c.POINTER(c.c_ulong),c.POINTER(c.c_ulong),
                               c.POINTER(c.POINTER(c.c_ulong)),c.POINTER(c.c_uint)]
        x.XFree.argtypes=[c.c_void_p]
        root,parent,count=c.c_ulong(),c.c_ulong(),c.c_uint()
        children=c.POINTER(c.c_ulong)()
        x.XQueryTree(connection,x.XDefaultRootWindow(connection),c.byref(root),c.byref(parent),c.byref(children),c.byref(count))
        try:
            identifiers=[hex(children[i]) for i in range(count.value)]
        finally:
            if children:x.XFree(children)
        found=[]
        for identifier in identifiers:
            properties=subprocess.run(['xprop','-id',identifier,'_NET_WM_PID','_NET_WM_WINDOW_TYPE'],capture_output=True,text=True).stdout
            if '_NET_WM_WINDOW_TYPE_POPUP_MENU' in properties and re.search(r'= '+str(child.pid)+r'\b',properties):
                found.append(identifier)
        return found

    def gesture(name, start, delta):
        before = window()
        motion(start)
        time.sleep(.12)
        button(True)
        try:
            # QWK hands the gesture to the WM on the first motion. Keep this
            # activation step small so it cannot consume a large drag segment.
            motion((start[0]+1, start[1]+1))
            time.sleep(.12)
            for step in range(1, 13):
                motion((start[0] + delta[0]*step/12, start[1] + delta[1]*step/12))
                time.sleep(.04)
        finally:
            button(False)
        if name.startswith('title-menu-') and popup_windows():
            raise RuntimeError('Title-menu drag activated a popup on release before pointer motion')
        time.sleep(.15)
        samples = []
        for offset in ((35, 28), (-20, 15), (45, -18)):
            motion((start[0]+delta[0]+offset[0], start[1]+delta[1]+offset[1]))
            time.sleep(.22)
            current = window()
            samples.append(current['root_position'] + current['native_size'])
        result = {'name': name, 'before': before['root_position'] + before['native_size'],
                  'after_release': samples, 'stable': len({tuple(s) for s in samples}) == 1}
        report['gestures'].append(result)
        if not result['stable']:
            raise RuntimeError('Post-release geometry drift: ' + name)
        return before, window()

    try:
        child = subprocess.Popen([str(app), '--no-state'], env=dict(os.environ, WIDGETS_UI_SCALE='85'))
        deadline = time.monotonic()+15
        while True:
            try:
                window()
                break
            except RuntimeError:
                if child.poll() is not None or time.monotonic() > deadline:
                    raise
                time.sleep(.1)
        time.sleep(.5)
        # Fixture positioning only; gesture outcomes below never use geometry setters.
        initial = window()
        x.XMoveResizeWindow(connection, int(initial['id'], 16), 130, 110, 820, 520)
        x.XSync(connection, 0)
        time.sleep(.4)
        def navigation_edge():
            current=window();pixels=capture(x,connection)
            x0,y0=current['root_position'];width=pixels[0]
            row=y0+38+36+20
            def color(px):
                offset=(row*width+px)*3
                return pixels[2][offset:offset+3]
            sample=color(x0+38+12)
            if len(sample)!=3 or sample[2]<sample[0]+15:
                raise RuntimeError('Cannot identify selected navigation row in native pixels')
            matches=[px for px in range(x0+38+8,min(width,x0+38+340)) if color(px)==sample]
            return max(matches)+4
        edge=navigation_edge()
        pointer=(edge,window()['root_position'][1]+220)
        motion(pointer)
        report['sidebar_grabs']=[]
        for delta in (120,30,-30,30,-30,30,-30,30,-30):
            before_edge=navigation_edge()
            button(True)
            try:
                for step in range(1,9):
                    motion((pointer[0]+delta*step/8,pointer[1]));time.sleep(.03)
            finally:
                button(False)
            pointer=(pointer[0]+delta,pointer[1])
            # No pointer motion between release and the next press.
            time.sleep(.2)
            after_edge=navigation_edge()
            report['sidebar_grabs'].append({'delta':delta,'before_edge':before_edge,'after_edge':after_edge})
            if abs(after_edge-before_edge-delta)>3:
                save_png(image_directory/'sidebar-failed.png',capture(x,connection))
                raise RuntimeError('Navigation handle cannot be regrabbed at unchanged release point')
        if args.sidebar_only:
            report['status']='passed'
            return
        # This owned 85-percent fixture uses the same fixed caption/menu metrics.
        current=window();x0,y0=current['root_position']
        menu_point=(x0+38+145,y0+38+18)
        motion(menu_point);button(True);time.sleep(.08)
        if popup_windows():
            raise RuntimeError('Title menu opened before button release')
        button(False);time.sleep(.25)
        first=popup_windows()
        if len(first)!=1:
            raise RuntimeError('Native title menu click did not open the update menu')
        save_visible_app('title-update-menu.png')
        details=subprocess.run(['xwininfo','-id',first[0]],capture_output=True,text=True,check=True).stdout
        bounds=[int(re.search(label+r':\s*(-?\d+)',details).group(1)) for label in
                ('Absolute upper-left X','Absolute upper-left Y','Width','Height')]
        left,top,width,height=bounds
        # The owned 85% fixture reserves the shared 18-design-pixel shadow band.
        inset=round(18*1.10*.85)
        body_left,body_top=left+inset,top+inset
        body_right,body_bottom=left+width-inset,top+height-inset
        opened=capture(x,connection)
        motion((10,10));button(True);button(False);time.sleep(.25)
        closed=capture(x,connection)
        def difference(a,b,index):
            return max(abs(a[index+i]-b[index+i]) for i in (0,1,2))
        body_mask=[];shadow_mask=[]
        for py in range(max(0,top-22),min(closed[1],top+height+22),3):
            for px in range(max(0,left-22),min(closed[0],left+width+22),3):
                index=(py*closed[0]+px)*3
                inside=body_left+5<px<body_right-5 and body_top+5<py<body_bottom-5
                # Sample the menu's own side/bottom shadow, not the newly active
                # title button shining through its transparent top margin.
                in_surface=left<=px<left+width and top<=py<top+height
                outside=in_surface and py>body_top+5 and (px<body_left-2 or px>body_right+2 or py>body_bottom+2)
                if difference(opened[2],closed[2],index)>(18 if inside else 3):
                    if inside:body_mask.append(index)
                    elif outside:shadow_mask.append(index)
        if len(body_mask)<20 or len(shadow_mask)<20:
            raise RuntimeError('Popup presentation masks do not contain both content and shadow')
        report['popup_transitions']=[]
        for cycle in range(20):
            for opening in (True,False):
                motion(menu_point if opening else (10,10));button(True);button(False)
                samples=[]
                for sample in range(8):
                    pixels=capture(x,connection)
                    body=sum(difference(pixels[2],closed[2],i)>10 for i in body_mask)/len(body_mask)
                    shadow=sum(difference(pixels[2],closed[2],i)>3 for i in shadow_mask)/len(shadow_mask)
                    samples.append([round(body,3),round(shadow,3)])
                    if body<.1 and shadow>.4:
                        save_png(image_directory/'popup-shadow-only.png',pixels)
                        raise RuntimeError('Shadow-only popup frame: '+str((cycle,opening,sample,body,shadow)))
                    time.sleep(.004)
                report['popup_transitions'].append({'cycle':cycle,'opening':opening,'samples':samples})
                time.sleep(.06)
        motion(menu_point);button(True);button(False);time.sleep(.15)
        next_point=(menu_point[0]+55,menu_point[1])
        motion(next_point);time.sleep(.25)
        second=popup_windows()
        if len(second)!=1 or second==first:
            raise RuntimeError('Native title-menu hover did not switch groups')
        button(True);button(False);time.sleep(.25)
        if popup_windows():
            raise RuntimeError('Second title-menu click reopened its popup')
        motion(menu_point);button(True);button(False);time.sleep(.2)
        if len(popup_windows())!=1:
            raise RuntimeError('Could not prepare the open-menu native drag case')
        before,after=gesture('title-menu-drag',menu_point,(150,75))
        if popup_windows() or after['root_position'][0]-before['root_position'][0]<100:
            raise RuntimeError('Dragging a title-menu button activated a menu or failed to move')
        current=window();x0,y0=current['root_position']
        gesture('title-menu-drag-return',(x0+38+145,y0+38+18),(-150,-75))
        report['title_menus']={'release_only':True,'hover_switch':True,'second_click_closes':True,'native_drag':True}
        for cycle, delta in enumerate(((250, 90), (-240, -85), (230, 100), (-240, -105))*3):
            current = window()
            x0, y0 = current['root_position']
            extents = re.search(r'_GTK_FRAME_EXTENTS\(CARDINAL\) = (\d+), (\d+), (\d+), (\d+)', current['properties'])
            if not extents:
                raise RuntimeError('Missing visible-frame extents')
            left, right, top, bottom = map(int, extents.groups())
            before, after = gesture('caption-'+str(cycle), (x0+left+340, y0+top+18), delta)
            actual = [after['root_position'][i]-before['root_position'][i] for i in (0, 1)]
            if any(abs(actual[i]-delta[i]) > 4 for i in (0, 1)):
                raise RuntimeError('Native caption drag did not follow pointer: '+str(actual))
        for name, horizontal, vertical in (('left',-1,0),('right',1,0),('top',0,-1),('bottom',0,1),
                                           ('top-left',-1,-1),('top-right',1,-1),
                                           ('bottom-left',-1,1),('bottom-right',1,1)):
            current = window()
            x0, y0 = current['root_position']
            width, height = current['native_size']
            px = x0+left+3 if horizontal < 0 else x0+width-right-3 if horizontal > 0 else x0+width//2
            py = y0+top+3 if vertical < 0 else y0+height-bottom-3 if vertical > 0 else y0+height//2
            # Small outward gestures keep all eight targets inside this desktop.
            before, after = gesture(name+'-resize', (px, py), (horizontal*16, vertical*12))
            actual = [after['native_size'][i]-before['native_size'][i] for i in (0, 1)]
            expected = [abs(horizontal)*16, abs(vertical)*12]
            if any(abs(actual[i]-expected[i]) > 4 for i in (0, 1)):
                raise RuntimeError('Native resize did not follow pointer: '+name+str(actual))
        def maximized():
            state = subprocess.check_output(['xprop', '-id', window()['id'], '_NET_WM_STATE'], text=True)
            return '_NET_WM_STATE_MAXIMIZED_HORZ' in state and '_NET_WM_STATE_MAXIMIZED_VERT' in state

        def double_click_caption():
            current = window()
            extents = re.search(r'_GTK_FRAME_EXTENTS\(CARDINAL\) = (\d+), (\d+), (\d+), (\d+)', current['properties'])
            if not extents:
                raise RuntimeError('Missing caption extents')
            margins = list(map(int, extents.groups()))
            motion((current['root_position'][0]+margins[0]+340, current['root_position'][1]+margins[2]+18))
            for _ in range(2):
                button(True)
                button(False)
                time.sleep(.08)
            time.sleep(.5)

        report['state_cycles'] = []
        normal_size = window()['native_size']
        for cycle in range(3):
            double_click_caption()
            if not maximized():
                raise RuntimeError('Caption double click failed to maximize')
            if cycle == 2:
                save_visible_app('maximized.png')
            double_click_caption()
            if maximized() or window()['native_size'] != normal_size:
                raise RuntimeError('Caption double click failed to restore normal size')
            report['state_cycles'].append({'cycle': cycle, 'restored_size': window()['native_size']})
        save_visible_app('restored.png')
        double_click_caption()
        if not maximized():
            raise RuntimeError('Maximized drag fixture did not maximize')
        current = window()
        gesture('drag-from-maximized', (current['root_position'][0]+450, current['root_position'][1]+18), (-80, 145))
        if maximized() or window()['native_size'] != normal_size:
            raise RuntimeError('Native maximized drag failed to restore normal size')
        save_visible_app('drag-restored.png')
        report['status'] = 'passed'
    except Exception as error:
        report.update(status='failed', error=str(error))
        raise
    finally:
        xt.XTestFakeButtonEvent(connection, 1, 0, 0)
        x.XSync(connection, 0)
        if child is not None and child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
        time.sleep(.7)
        after = capture(x, connection)
        save_png(image_directory/'after-close.png', after)
        report['after_close_changed_pixels'] = sum(
            baseline[2][i:i+3] != after[2][i:i+3] for i in range(0,len(baseline[2]),3))
        x.XCloseDisplay(connection)
        if report['after_close_changed_pixels']:
            report.update(status='failed', error='Desktop pixels did not return to baseline after close')
        Path(args.report).write_text(json.dumps(report, indent=2), encoding='utf-8')
        if report['after_close_changed_pixels']:
            raise RuntimeError(report['error'])


if __name__ == '__main__':
    main()
