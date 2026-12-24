# -*- coding: utf-8 -*-
"""进程工具：只干“看进程活没活、悄悄删文件”这两件小事。

从 common.py 拆出来（第 27 轮）：common.py 是桥的公共底座，
进程生死不属于它；video_io.py / task_control.py 直接从这里 import，
不再经过 common.py 中转。
"""
from __future__ import annotations

import json
import os
import sys
import time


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


def _pid_identity(pid):
    """进程身份 (创建时间 FILETIME, 镜像文件名小写)；查不到回 None。

    只看 pid 号码会被系统回收复用骗到（2026-12-20 实测：runner 的
    pid 被 svchost 复用，软件误报还在跑还提示用户去杀进程）。
    身份核对：创建时间 + 镜像名都对上才算同一个进程。"""
    if not isinstance(pid, int) or isinstance(pid, bool) or pid <= 0 \
            or pid > 2**31 - 1:
        return None
    if sys.platform != "win32":
        try:
            with open("/proc/%d/stat" % pid, "rb") as fh:
                start = fh.read().rsplit(b")", 1)[-1].split()[19]
            exe = os.path.basename(os.readlink("/proc/%d/exe" % pid))
            return (int(start), exe.lower())
        except (OSError, ValueError, IndexError):
            return None
    import ctypes
    from ctypes import wintypes
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    handle = kernel32.OpenProcess(0x1000, False, pid)
    if not handle:
        return None
    try:
        creation = wintypes.FILETIME()
        exit_t = wintypes.FILETIME()
        kernel_t = wintypes.FILETIME()
        user_t = wintypes.FILETIME()
        if not kernel32.GetProcessTimes(
                handle, ctypes.byref(creation), ctypes.byref(exit_t),
                ctypes.byref(kernel_t), ctypes.byref(user_t)):
            return None
        created = (creation.dwHighDateTime << 32) | creation.dwLowDateTime
        buf = ctypes.create_unicode_buffer(1024)
        size = wintypes.DWORD(len(buf))
        image = ""
        if kernel32.QueryFullProcessImageNameW(
                handle, 0, buf, ctypes.byref(size)):
            image = os.path.basename(buf.value).lower()
        return (created, image)
    finally:
        kernel32.CloseHandle(handle)


def write_pid_file(path, pid, module=""):
    """pid 锁文件写 JSON：pid + 创建时间 + 镜像名 + 模块 + 写入时刻。"""
    ident = _pid_identity(pid)
    data = {"pid": pid, "module": module, "written_at": time.time()}
    if ident:
        data["created"], data["image"] = ident
    try:
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(json.dumps(data))
    except OSError:
        pass


def read_pid_file(path):
    """读 pid 锁：新格式 JSON / 旧格式纯数字都认；坏文件回 {}。"""
    try:
        with open(path, "r", encoding="utf-8") as fh:
            raw = fh.read().strip()
    except OSError:
        return {}
    try:
        data = json.loads(raw)
        if isinstance(data, dict) and isinstance(data.get("pid"), int):
            return data
    except ValueError:
        pass
    try:
        return {"pid": int(raw)}
    except ValueError:
        return {}


def pid_file_holder(path):
    """锁文件里那个进程还活着且身份对得上吗？对得上回 pid，否则 0。

    残留锁（进程已死 / pid 被别的程序复用 / 旧格式但镜像不是
    python）一律算陈旧，调用方直接覆盖接着跑，绝不让用户去
    任务管理器杀进程或手动删文件。"""
    data = read_pid_file(path)
    pid = data.get("pid") or 0
    if not pid or not _pid_alive(pid):
        return 0
    ident = _pid_identity(pid)
    if ident is None:
        # 查不到身份（权限等）：新格式锁保守算活着防双写，
        # 旧格式纯数字没有身份可核，算陈旧。
        return pid if data.get("created") else 0
    created, image = ident
    if data.get("created"):
        return pid if int(data["created"]) == created else 0
    # 旧格式锁：只认 python 镜像，svchost 之类一律陈旧。
    return pid if image.startswith("python") else 0
