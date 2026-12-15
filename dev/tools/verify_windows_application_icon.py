"""Inspect an owned real source-entry window, not a replacement test widget."""
import argparse
import ctypes
import json
import os
from pathlib import Path
from generate_application_info import load_application
import subprocess
import time


def embedded_groups(path):
    function=ctypes.windll.shell32.ExtractIconExW
    function.argtypes=[ctypes.c_wchar_p,ctypes.c_int,ctypes.c_void_p,ctypes.c_void_p,ctypes.c_uint]
    function.restype=ctypes.c_uint
    return function(str(path),-1,None,None,0)


def inspect_window(handle,product,icon_source,output,launcher):
    import pythoncom
    import win32con
    import win32gui
    import win32ui
    from win32com.propsys import propsys,pscon
    from PIL import Image,ImageChops,ImageStat
    store=propsys.SHGetPropertyStoreForWindow(handle,propsys.IID_IPropertyStore)
    identity=store.GetValue(pscon.PKEY_AppUserModel_ID).GetValue()
    resource=store.GetValue(pscon.PKEY_AppUserModel_RelaunchIconResource).GetValue()
    command=store.GetValue(pscon.PKEY_AppUserModel_RelaunchCommand).GetValue()
    display=store.GetValue(pscon.PKEY_AppUserModel_RelaunchDisplayNameResource).GetValue()
    if command!='"'+str(launcher)+'"' or display!=product:raise AssertionError('Wrong public taskbar relaunch metadata')
    if identity!='Frame.'+product+'.Runtime':raise AssertionError('Wrong real-window taskbar identity: '+str(identity))
    if not resource or not Path(resource.rsplit(',',1)[0]).is_file():raise AssertionError('Missing taskbar icon resource')
    icons=[win32gui.SendMessage(handle,win32con.WM_GETICON,kind,0) for kind in (win32con.ICON_BIG,win32con.ICON_SMALL)]
    if not all(icons):raise AssertionError('Real-window large/small native icon missing')
    information=win32gui.GetIconInfo(icons[0])
    try:size=win32gui.GetObject(information[4]).bmWidth
    finally:
        for bitmap_handle in information[3:5]:
            if bitmap_handle:win32gui.DeleteObject(bitmap_handle)
    screen=win32gui.GetDC(0);source=win32ui.CreateDCFromHandle(screen);memory=source.CreateCompatibleDC()
    bitmap=win32ui.CreateBitmap();bitmap.CreateCompatibleBitmap(source,size,size)
    previous=memory.SelectObject(bitmap)
    try:
        memory.FillSolidRect((0,0,size,size),0)
        win32gui.DrawIconEx(memory.GetSafeHdc(),0,0,icons[0],size,size,0,None,win32con.DI_NORMAL)
        rendered=Image.frombuffer('RGB',(size,size),bitmap.GetBitmapBits(True),'raw','BGRX',0,1)
        with Image.open(icon_source) as chosen:
            expected=Image.new('RGB',(size,size));image=chosen.convert('RGBA').resize((size,size),Image.Resampling.LANCZOS)
            expected.paste(image,mask=image.getchannel('A'))
        rms=sum(ImageStat.Stat(ImageChops.difference(rendered,expected)).rms)/3
        rendered.save(output)
        if rms>12:raise AssertionError('Real native icon differs from chosen artwork: RMS='+str(rms))
    finally:
        memory.SelectObject(previous);win32gui.DeleteObject(bitmap.GetHandle());memory.DeleteDC();source.DeleteDC();win32gui.ReleaseDC(0,screen)
    return dict(app_user_model_id=identity,relaunch_icon=resource,relaunch_command=command,relaunch_display_name=display,large_and_small_icons=True,native_icon_size=size,artwork_rms=rms,rendered_icon=str(output))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--launcher',type=Path,required=True)
    parser.add_argument('--report',type=Path,required=True);parser.add_argument('--product',default=load_application(Path(__file__).resolve().parents[2]/'dev/config/application.json')['product'])
    args=parser.parse_args()
    if os.name!='nt':raise SystemExit('Windows real-window probe only')
    import pythoncom
    import win32gui
    import win32process
    import win32con
    executable=args.executable.resolve();launcher=args.launcher.resolve();report=args.report.resolve()
    report.parent.mkdir(parents=True,exist_ok=True)
    image=report.with_suffix('.window.png');icon=report.with_suffix('.icon.png')
    if image.exists() or icon.exists():raise RuntimeError('Use a fresh report pathname')
    groups={str(path):embedded_groups(path) for path in (executable,launcher)}
    if not all(groups.values()):raise AssertionError('Main/launcher embedded icon resource missing: '+str(groups))
    pythoncom.CoInitialize()
    try:
        observed={}
        with subprocess.Popen([str(executable),'--screenshot',str(image)],cwd=report.parent) as process:
            idle=ctypes.windll.user32.WaitForInputIdle
            idle.argtypes=[ctypes.c_void_p,ctypes.c_uint];idle.restype=ctypes.c_uint
            if idle(int(process._handle),10000)!=0:raise AssertionError('Real GUI did not reach its input-idle barrier')
            deadline=time.monotonic()+30
            while process.poll() is None and time.monotonic()<deadline:
                handle=win32gui.FindWindow(None,args.product)
                if (handle and not observed and win32process.GetWindowThreadProcessId(handle)[1]==process.pid
                    and win32gui.IsWindowVisible(handle)
                    and not win32gui.GetWindowLong(handle,win32con.GWL_EXSTYLE)&win32con.WS_EX_TOOLWINDOW):
                    observed=inspect_window(handle,args.product,
                        Path(__file__).resolve().parents[2]/'ui_runtime/resources/branding/application-64.png',icon,launcher)
                time.sleep(.01)
            process.wait(timeout=5)
            if process.returncode:raise AssertionError('Real application failed: '+str(process.returncode))
        if not observed or not image.is_file():raise AssertionError('No real source-entry window observed')
        report.write_text(json.dumps(dict(executable=str(executable),embedded_icon_groups=groups,window=observed,
            screenshot=str(image),scope='real HWND properties and icon pixels; Explorer taskbar presentation is separate'),indent=2),encoding='utf-8')
        print(report)
    finally:pythoncom.CoUninitialize()


if __name__=='__main__':main()
