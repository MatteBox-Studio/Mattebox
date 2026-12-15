"""Own one visible X11 host window without requesting focus or raising it."""
import ctypes as C
import ctypes.util
import os
import socket


class Hints(C.Structure):
    _fields_=[('flags',C.c_long),('input',C.c_int),('initial_state',C.c_int),
              ('icon_pixmap',C.c_ulong),('icon_window',C.c_ulong),('icon_x',C.c_int),
              ('icon_y',C.c_int),('icon_mask',C.c_ulong),('window_group',C.c_ulong)]


class BackgroundDesktopWindow:
    def __init__(self,title,width=1280,height=800):
        self.x=C.CDLL(ctypes.util.find_library('X11'));self.display=None;self.window=0
        signatures={
            'XOpenDisplay':([C.c_char_p],C.c_void_p),'XDefaultRootWindow':([C.c_void_p],C.c_ulong),
            'XCreateSimpleWindow':([C.c_void_p,C.c_ulong,C.c_int,C.c_int,C.c_uint,C.c_uint,C.c_uint,C.c_ulong,C.c_ulong],C.c_ulong),
            'XStoreName':([C.c_void_p,C.c_ulong,C.c_char_p],C.c_int),
            'XInternAtom':([C.c_void_p,C.c_char_p,C.c_int],C.c_ulong),
            'XChangeProperty':([C.c_void_p,C.c_ulong,C.c_ulong,C.c_ulong,C.c_int,C.c_int,C.c_void_p,C.c_int],C.c_int),
            'XSetWMHints':([C.c_void_p,C.c_ulong,C.POINTER(Hints)],C.c_int),
            'XMapWindow':([C.c_void_p,C.c_ulong],C.c_int),'XLowerWindow':([C.c_void_p,C.c_ulong],C.c_int),
            'XDestroyWindow':([C.c_void_p,C.c_ulong],C.c_int),'XSync':([C.c_void_p,C.c_int],C.c_int),
            'XCloseDisplay':([C.c_void_p],C.c_int)}
        for name,(arguments,result) in signatures.items():
            function=getattr(self.x,name);function.argtypes=arguments;function.restype=result
        self.display=self.x.XOpenDisplay(None)
        if not self.display:raise RuntimeError('Cannot open the host display for background preview')
        try:
            self.window=self.x.XCreateSimpleWindow(self.display,self.x.XDefaultRootWindow(self.display),0,0,width,height,0,0,0)
            if not self.window:raise RuntimeError('Cannot create the owned preview host')
            self.x.XStoreName(self.display,self.window,title.encode('utf-8'))
            # ICCCM InputHint plus EWMH user-time zero must precede MapWindow.
            hints=Hints();hints.flags=3;hints.input=0;hints.initial_state=1
            self.x.XSetWMHints(self.display,self.window,C.byref(hints))
            self.cardinal('_NET_WM_USER_TIME',0)
            self.cardinal('_NET_WM_PID',os.getpid())
            self.atoms('_NET_WM_STATE',['_NET_WM_STATE_BELOW'])
            self.atoms('_NET_WM_WINDOW_TYPE',['_NET_WM_WINDOW_TYPE_NORMAL'])
            machine=socket.getfqdn().encode('utf-8')
            self.x.XChangeProperty(self.display,self.window,self.atom('WM_CLIENT_MACHINE'),self.atom('STRING'),8,0,machine,len(machine))
            self.x.XSync(self.display,False)
        except BaseException:self.close();raise

    def atom(self,name):return self.x.XInternAtom(self.display,name.encode('ascii'),False)
    def cardinal(self,name,value):
        data=(C.c_ulong*1)(value)
        self.x.XChangeProperty(self.display,self.window,self.atom(name),self.atom('CARDINAL'),32,0,data,1)
    def atoms(self,name,values):
        data=(C.c_ulong*len(values))(*(self.atom(value) for value in values))
        self.x.XChangeProperty(self.display,self.window,self.atom(name),self.atom('ATOM'),32,0,data,len(values))
    def show_below(self):
        self.x.XMapWindow(self.display,self.window)
        self.x.XLowerWindow(self.display,self.window)
        self.x.XSync(self.display,False)
    def close(self):
        if self.display:
            if self.window:self.x.XDestroyWindow(self.display,self.window)
            self.x.XCloseDisplay(self.display);self.display=None;self.window=0
