"""双击 run_mattebox_preview.cmd 时先跑本文件：报告“最新版在哪、这次改了什么”。

打印程序位置、编译时间、本次改动，并核对源码有没有比 exe 新（改了没编就报警，
避免又对着旧界面调效果）。软件已经在跑、但跑的不是这个 exe 时也会点出来——
那种时候双击预览脚本不会开新窗口，很容易误以为“改了没生效”。

中文为什么写在这里而不是 .cmd 里：cmd.exe 解析 UTF-8 批处理会把多字节字符
读串行（报“不是内部或外部命令”），所以 run_mattebox_preview.cmd 保持纯 ASCII，
中文一律由 Python 直接写控制台。

每次改完代码的顺序：编译 → 改下面的 LATEST_BUILD / LATEST_CHANGE → 双击预览脚本。
退出码：0 = 源码和 exe 同步；1 = exe 不存在；3 = 有源码比 exe 新。
"""
import ctypes
import sys
from ctypes import wintypes
from datetime import datetime
from pathlib import Path

# ====== 每次编译完只改这两行：编译时间 + 这次改了什么 ======
LATEST_BUILD = '2026-12-19 21:41'
LATEST_CHANGE = ('节点端口等边三角贴边：输入等边三角边长16整体在节点外、尖抵边框指向内部，输出方块边长12整体在节点外侧、内边贴边框不骑线；颜色分类型、描边统一，连线接到端口外侧，命中/悬停跟随新几何。其余 v4 定稿不变。')
# =

# 会被编进 MatteBox.exe 的东西：源码、界面资源、内嵌的发布说明/配置。
WATCHED_DIRECTORIES = ('ui_runtime/cpp', 'ui_runtime/config', 'ui_runtime/resources')
WATCHED_SUFFIXES = {'.cpp', '.h', '.qrc', '.ui', '.ts', '.svg', '.png', '.json', '.md', '.txt'}
EXIT_FRESH, EXIT_MISSING, EXIT_STALE = 0, 1, 3
BUILD_COMMAND = r'dev\tools\build_windows.cmd --sdk-qt --target MatteBox --target FrameLauncher'
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


def running_copies():
    """每个正在跑的 MatteBox.exe 的完整路径；读不到就返回空表（不挡启动）。"""
    try:
        kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
        psapi = ctypes.WinDLL('psapi', use_last_error=True)
        psapi.EnumProcesses.argtypes = (
            ctypes.POINTER(wintypes.DWORD), wintypes.DWORD, ctypes.POINTER(wintypes.DWORD))
        psapi.EnumProcesses.restype = wintypes.BOOL
        kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        kernel32.OpenProcess.restype = wintypes.HANDLE
        kernel32.QueryFullProcessImageNameW.argtypes = (
            wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD))
        kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
        kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
        capacity, identifiers = 1024, None
        while identifiers is None:
            identifiers = (wintypes.DWORD * capacity)()
            used = wintypes.DWORD()
            if not psapi.EnumProcesses(identifiers, ctypes.sizeof(identifiers), ctypes.byref(used)):
                return []
            count = used.value // ctypes.sizeof(wintypes.DWORD)
            if count < capacity:
                break
            capacity *= 2
            identifiers = None
        buffer = ctypes.create_unicode_buffer(32768)
        paths = []
        for index in range(count):
            handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, identifiers[index])
            if not handle:
                continue
            try:
                length = wintypes.DWORD(len(buffer))
                if kernel32.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(length)):
                    if Path(buffer.value).name.lower() == 'mattebox.exe':
                        paths.append(buffer.value)
            finally:
                kernel32.CloseHandle(handle)
        return paths
    except (AttributeError, OSError, ValueError):
        return []


def stamp(seconds):
    return datetime.fromtimestamp(seconds).strftime('%Y-%m-%d %H:%M')


def newest_source(root):
    newest = None
    for directory in WATCHED_DIRECTORIES:
        for path in (root / directory).rglob('*'):
            if not path.is_file() or path.suffix not in WATCHED_SUFFIXES:
                continue
            if newest is None or path.stat().st_mtime > newest.stat().st_mtime:
                newest = path
    return newest


def main():
    root = Path(sys.argv[1]).resolve()
    executable = root / 'build/sdk/MatteBox.exe'
    print()
    print('  MatteBox 本机预览')
    print()
    print('    程序位置：' + str(executable))
    print('    本次改动：' + LATEST_BUILD + '  ' + LATEST_CHANGE)
    if not executable.is_file():
        print()
        print('    还没有编译过：上面那个 exe 不存在。')
        print('    先编译：' + BUILD_COMMAND)
        return EXIT_MISSING
    built = executable.stat().st_mtime
    print('    编译时间：' + stamp(built))
    source = newest_source(root)
    if source is not None and source.stat().st_mtime > built:
        print()
        print('    注意：源码比这个 exe 新（' + stamp(source.stat().st_mtime) + ' 改过 '
              + source.relative_to(root).as_posix() + '），现在看到的是旧界面。')
        print('    先编译：' + BUILD_COMMAND)
        print('    按任意键仍然用这个旧版本启动；要最新效果就关掉窗口、编译完再双击。')
        return EXIT_STALE
    print('    源码和 exe 同步：这就是最新版。')
    others = [path for path in running_copies() if path.lower() != str(executable).lower()]
    if others:
        print()
        print('    注意：已经有一个不是最新版的 MatteBox 在跑：')
        for path in others:
            print('      ' + path)
        print('    先关掉它再双击，否则不会开新窗口，看起来就像“改了没生效”。')
    return EXIT_FRESH


if __name__ == '__main__':
    sys.exit(main())
