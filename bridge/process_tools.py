# -*- coding: utf-8 -*-
"""进程工具：只干“看进程活没活、悄悄删文件”这两件小事。

从 common.py 拆出来（第 27 轮）：common.py 是桥的公共底座，
进程生死不属于它；video_io.py / task_control.py 直接从这里 import，
不再经过 common.py 中转。
"""
from __future__ import annotations

import os
import sys


def _pid_alive(pid):
    """pid 对应的进程还活着吗（锁文件/ pid 文件里读出来的）？"""
    # 负 pid 不能传给 os.kill：kill(-1, 0) 是给所有进程发信号
    # 的语义，锁文件被写坏成负数时会误判/误伤。
    if not isinstance(pid, int) or isinstance(pid, bool) or pid <= 0 \
            or pid > 2**31 - 1:
        return False  # 锁文件写坏成天文数字：os.kill 会 OverflowError
    if sys.platform == "win32":
        # Windows 上 os.kill(pid, 0) 不是存活探测：信号 0 等于
        # CTRL_C_EVENT，会给对方控制台进程组发 Ctrl+C（可能误杀
        # 另一个 MatteBox），且活/死都可能抛错。用 Win32
        # OpenProcess + GetExitCodeProcess 只读查询。
        import ctypes
        from ctypes import wintypes
        process_query_limited = 0x1000
        still_active = 259
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        handle = kernel32.OpenProcess(process_query_limited, False, pid)
        if not handle:
            # ERROR_ACCESS_DENIED=5：进程在但没权限查，算活着，
            # 别把活锁当陈旧锁删掉导致双写。
            return ctypes.get_last_error() == 5
        try:
            code = wintypes.DWORD()
            if not kernel32.GetExitCodeProcess(handle, ctypes.byref(code)):
                return True
            return code.value == still_active
        finally:
            kernel32.CloseHandle(handle)
    try:
        os.kill(pid, 0)
        return True
    except PermissionError:
        return True  # 进程活着，只是没权限发信号
    except OSError:
        return False


def _remove_quiet(path):
    """删一个文件，删不掉就算了（别让清理失败盖掉真正的错）。"""
    try:
        if path and os.path.isfile(path):
            os.remove(path)
    except OSError:
        pass
