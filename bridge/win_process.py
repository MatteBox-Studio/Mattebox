# -*- coding: utf-8 -*-
"""Windows 子进程树挂起/恢复（暂停任务用）。

Windows 没有 SIGSTOP/SIGCONT，以前暂停直接回“不支持”。
这里用 ctypes 调 Windows API 真实现：
  1. Toolhelp 快照枚举全部进程，按父子关系找出目标进程的整棵树
     （runner 可能再起 ffmpeg/torch 子进程，只冻父进程没用）；
  2. 对树里每个进程 OpenProcess(PROCESS_SUSPEND_RESUME)，
     再调 ntdll 的 NtSuspendProcess / NtResumeProcess 挂起/恢复
     它的全部线程（这是系统内部接口，任务管理器的“挂起”用的
     也是它；比逐个线程 SuspendThread 更不容易漏新线程）。
错误处理：
  - 进程已退出：返回 (False, 中文原因)，不算假成功；
  - 权限不足（比如子进程以管理员身份跑、桥不是）：返回中文原因，
    写清怎么修（以相同权限重启 MatteBox）；
  - 挂起中途某个子进程失败：把已经挂起的逐个恢复，别留半冻的树。
本机是 Linux，无法实机验证 Windows 路径；纯逻辑（建树、失败回滚）
拆成可注入 api 的函数，单测在 Linux 上用假 api 覆盖。
"""
from __future__ import annotations

import ctypes
import os

PROCESS_SUSPEND_RESUME = 0x0800
TH32CS_SNAPPROCESS = 0x00000002
INVALID_HANDLE_VALUE = -1
ERROR_ACCESS_DENIED = 5
ERROR_INVALID_PARAMETER = 87


class _ProcessEntry32(ctypes.Structure):
    _fields_ = [
        ("dwSize", ctypes.c_ulong),
        ("cntUsage", ctypes.c_ulong),
        ("th32ProcessID", ctypes.c_ulong),
        ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
        ("th32ModuleID", ctypes.c_ulong),
        ("cntThreads", ctypes.c_ulong),
        ("th32ParentProcessID", ctypes.c_ulong),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", ctypes.c_ulong),
        ("szExeFile", ctypes.c_wchar * 260),
    ]


def descendants(root_pid, pairs):
    """从 (pid, ppid) 列表里找出 root_pid 的整棵进程树（含自己）。
    父进程在子进程之前（先冻父再冻子，避免父在冻子期间又起新子进程）；
    环（pid 复用造成的假父子）用 seen 挡住，不死循环。"""
    children = {}
    for pid, ppid in pairs:
        if pid and pid != ppid:
            children.setdefault(ppid, []).append(pid)
    order = []
    seen = set()
    stack = [root_pid]
    while stack:
        pid = stack.pop(0)
        if pid in seen:
            continue
        seen.add(pid)
        order.append(pid)
        stack.extend(children.get(pid, []))
    return order


class _WinApi:
    """真 Windows API 的薄封装；单测注入同形状的假对象。"""

    def __init__(self):
        if os.name != "nt":
            raise OSError("win_process 只能在 Windows 上用")
        self._kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self._ntdll = ctypes.WinDLL("ntdll", use_last_error=True)
        k = self._kernel32
        k.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
        k.CreateToolhelp32Snapshot.argtypes = [ctypes.c_ulong, ctypes.c_ulong]
        k.Process32FirstW.argtypes = [ctypes.c_void_p,
                                      ctypes.POINTER(_ProcessEntry32)]
        k.Process32NextW.argtypes = [ctypes.c_void_p,
                                     ctypes.POINTER(_ProcessEntry32)]
        k.OpenProcess.restype = ctypes.c_void_p
        k.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int,
                                  ctypes.c_ulong]
        k.CloseHandle.argtypes = [ctypes.c_void_p]
        # NtSuspendProcess/NtResumeProcess 返回 NTSTATUS，0 = 成功。
        self._ntdll.NtSuspendProcess.argtypes = [ctypes.c_void_p]
        self._ntdll.NtSuspendProcess.restype = ctypes.c_long
        self._ntdll.NtResumeProcess.argtypes = [ctypes.c_void_p]
        self._ntdll.NtResumeProcess.restype = ctypes.c_long

    def list_processes(self):
        """[(pid, ppid), ...]；快照失败返回 None。"""
        snap = self._kernel32.CreateToolhelp32Snapshot(
            TH32CS_SNAPPROCESS, 0)
        # c_void_p 读回来的 INVALID_HANDLE_VALUE 是全 1 位模式
        #（64 位下是 0xFFFFFFFFFFFFFFFF，不是 -1），两种都认。
        if not snap or snap in (INVALID_HANDLE_VALUE,
                                0xFFFFFFFF, 0xFFFFFFFFFFFFFFFF):
            return None
        pairs = []
        try:
            entry = _ProcessEntry32()
            entry.dwSize = ctypes.sizeof(_ProcessEntry32)
            ok = self._kernel32.Process32FirstW(snap, ctypes.byref(entry))
            while ok:
                pairs.append((int(entry.th32ProcessID),
                              int(entry.th32ParentProcessID)))
                entry.dwSize = ctypes.sizeof(_ProcessEntry32)
                ok = self._kernel32.Process32NextW(snap, ctypes.byref(entry))
        finally:
            self._kernel32.CloseHandle(snap)
        return pairs

    def suspend_one(self, pid):
        return self._one(pid, suspend=True)

    def resume_one(self, pid):
        return self._one(pid, suspend=False)

    def _one(self, pid, suspend):
        """挂起/恢复单个进程。返回 (ok, 错误码)；ok 时错误码 0。"""
        handle = self._kernel32.OpenProcess(
            PROCESS_SUSPEND_RESUME, False, pid)
        if not handle:
            return False, ctypes.get_last_error()
        try:
            fn = (self._ntdll.NtSuspendProcess if suspend
                  else self._ntdll.NtResumeProcess)
            status = fn(handle)
            if status != 0:
                # NTSTATUS 转成近似的 Win32 错误码给上层分原因：
                # STATUS_ACCESS_DENIED=0xC0000022，其余按已退出处理。
                if status & 0xFFFFFFFF == 0xC0000022:
                    return False, ERROR_ACCESS_DENIED
                return False, ERROR_INVALID_PARAMETER
            return True, 0
        finally:
            self._kernel32.CloseHandle(handle)


def _describe(err, pid, action):
    if err == ERROR_ACCESS_DENIED:
        return ("权限不足，%s不了进程 %d：子进程可能以管理员身份在跑，"
                "而 MatteBox 不是。关掉 MatteBox，右键“以管理员身份运行”"
                "再试；或者直接点“取消”停掉任务。" % (action, pid))
    return ("进程 %d 已经退出了（或不存在），%s不了：任务可能刚跑完，"
            "等一下看结果。" % (pid, action))


def suspend_process_tree(root_pid, api=None):
    """挂起 root_pid 整棵进程树。返回 (ok, 中文原因)。
    任一进程挂起失败就把已挂起的恢复回去，不留半冻状态；
    子进程在枚举后、挂起前自己退出的不算失败（它本来就没了）。"""
    api = api or _WinApi()
    pairs = api.list_processes()
    if pairs is None:
        return False, "读不到 Windows 进程列表，暂停不了：直接点“取消”停掉任务。"
    if root_pid not in [pid for pid, _ in pairs]:
        return False, _describe(ERROR_INVALID_PARAMETER, root_pid, "暂停")
    done = []
    for pid in descendants(root_pid, pairs):
        ok, err = api.suspend_one(pid)
        if ok:
            done.append(pid)
            continue
        if pid != root_pid and err != ERROR_ACCESS_DENIED:
            continue  # 子进程自己退出了，剩下的照冻
        for done_pid in reversed(done):
            api.resume_one(done_pid)
        return False, _describe(err, pid, "暂停")
    return True, ""


def resume_process_tree(root_pid, api=None):
    """恢复 root_pid 整棵进程树。返回 (ok, 中文原因)。
    恢复顺序子先父后（和挂起相反）；某个子进程已退出不算失败，
    根进程恢复失败才算失败——不然任务永远冻着还报“已继续”。"""
    api = api or _WinApi()
    pairs = api.list_processes()
    if pairs is None:
        # 枚举不到就至少把根进程恢复了，别让它冻死。
        ok, err = api.resume_one(root_pid)
        if ok:
            return True, ""
        return False, _describe(err, root_pid, "继续")
    root_err = None
    for pid in reversed(descendants(root_pid, pairs)):
        ok, err = api.resume_one(pid)
        if not ok and pid == root_pid:
            root_err = err
    if root_err is not None:
        return False, _describe(root_err, root_pid, "继续")
    return True, ""
