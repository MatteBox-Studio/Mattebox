# -*- coding: utf-8 -*-
"""按窗口分的错误日志：只记出错的，成功的 info 不记。

每个窗口一个文件：logs/<窗口>.log。桥和 runner 的错按调它的窗口归类，
界面发请求时带 params["window"]（如“抠像”），桥按它分文件。
CC 2026-12-10：每个窗口一个“导出日志”按钮，只导这个窗口的出错日志；
一条都没有就提示、不导空文件；文件打不开直说打不开，别假装没出错。"""
from __future__ import annotations

import os
import threading

from common import APP_DIR

LOG_DIR = os.path.join(APP_DIR, "logs")
LOG_MAX_BYTES = 1024 * 1024  # 单个窗口的日志超过 1MB 就截到最后 1000 行
LOG_MAX_LINES = 1000
_log_lock = threading.Lock()
_WINDOW_FILE_SAFE = set('/\\:*?"<>|')


def _sanitize_window_name(name):
    return "".join(
        c if c not in _WINDOW_FILE_SAFE and ord(c) >= 32 and ord(c) != 127
        else "_" for c in name)


def _safe_window(window):
    """D-3：window 必须是字符串才按它分文件——C++ 发来的 window
    万一不是字符串（比如数字/列表），.strip() 会直接打崩桥。
    非字符串一律当成“桥”，不崩、不报 PARAM_INVALID（日志不能拦正事）。"""
    if isinstance(window, str) and window.strip():
        # 第三轮：window 超长会让日志文件名超长、写不进去还静默；
        # 截到 64 字，正常窗口名（导入/抠像…）远用不到。
        return window.strip()[:64]
    return "桥"


def _log_error(window, method, code, message):
    """记一条出错日志。window 为空时归到“桥”下面。
    文件超过 1MB 时截到最后 1000 行，免得跑得久的任务把日志目录
    撑满（R20：日志目录满了）。截断是写临时文件再换名，换名是原子的；
    但 C++ 界面也往同一个文件里追加，换名那一瞬间它可能追加到旧文件
    上丢一行——丢的是日志行，不是业务数据，可以接受。"""
    name = _sanitize_window_name(_safe_window(window))
    path = os.path.join(LOG_DIR, name + ".log")
    try:
        with _log_lock:
            os.makedirs(LOG_DIR, exist_ok=True)
            import datetime
            ts = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
            flat = "；".join(str(message).splitlines()).strip()
            # 第三轮：一条超长消息（比如把整个参数列表 repr 进来）
            # 能把日志撑到几 MB，截断逻辑还要整文件读进内存。
            if len(flat) > 4000:
                flat = flat[:4000] + "…（太长已截断）"
            line = ("[%s] [%s] [%s] 错码=%s | 原因=%s\n"
                    % (ts, name, method, code, flat))
            if (os.path.isfile(path)
                    and os.path.getsize(path) > LOG_MAX_BYTES):
                with open(path, "r", encoding="utf-8", errors="replace") as f:
                    kept = f.readlines()[-LOG_MAX_LINES:]
                tmp = path + ".tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    f.writelines(kept)
                os.replace(tmp, path)
            with open(path, "a", encoding="utf-8") as f:
                f.write(line)
    except OSError:
        pass  # 日志写不进去不能把正事也拦下来


def _log_path(window):
    name = _sanitize_window_name(_safe_window(window))
    return os.path.join(LOG_DIR, name + ".log")


def _log_error_lines(window):
    lines, _unreadable = _read_log(window)
    return lines


def _read_log(window):
    """读日志行，返回 (lines, unreadable)。
    路径是目录/没权限/被占住都算 unreadable——以前路径是目录时
    isfile 为假、直接回 count:0，假装这个窗口没出过错。
    文件真不存在（还没记过错）才回空且 unreadable=False。"""
    path = _log_path(window)
    try:
        # D-11：日志里可能混进非法 UTF-8（别的程序写坏的），
        # errors="replace" 别让它变成 UnicodeDecodeError 冒泡成 INTERNAL_ERROR。
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            return [ln.rstrip("\n") for ln in f if ln.strip()], False
    except FileNotFoundError:
        return [], False
    except OSError:
        return [], True


def do_get_error_log(params):
    """读某个窗口的出错日志（给界面导出用，也给测试用）。
    只回这个窗口的、出错的那些行，不回别的窗口、不回 info。
    文件在但读不出来（是目录、被别的程序占住了）时回
    unreadable:true，别回 count:0 让人以为没出过错。"""
    window = params.get("window", "")
    lines, unreadable = _read_log(window)
    return {"window": _safe_window(window), "lines": lines,
            "count": len(lines), "unreadable": unreadable}
