# -*- coding: utf-8 -*-
"""任务控制：长任务的状态、停止、子进程生死、runner 调用。

只管“任务在跑还是停了、子进程杀不杀得掉”。
不管视频怎么解帧（video_io.py）、不管导出参数（export_validation.py）、
不管日志写哪（error_log.py）。
停止协议（CC 2026-12-10：加真实的停止按钮）：
  长任务在工作线程跑，主循环继续读 stdin，stopTask 才能插队进来；
  置停止标志 → 杀 runner/ffmpeg 子进程 → 等工作线程收尾（最多 10 秒）。
暂停协议：有子进程就冻子进程树（Linux SIGSTOP/SIGCONT，Windows 走
  win_process 的 NtSuspendProcess/NtResumeProcess）；桥进程内跑的步骤
  （导出写帧、合并、拷序列帧）靠 pause_event 在 _check_stop 处等。
  两条路都置 paused 标志，超时计时在暂停时不走。"""
from __future__ import annotations

import atexit
import json
import os
import signal
import subprocess
import sys
import threading

from common import (
    BRIDGE_DIR, MODULES_DIR, BridgeError, _emit, log, module_dir,
)
from process_tools import pid_file_holder, read_pid_file, write_pid_file


# ---- 停止任务的状态（stopTask 用）----
# 长任务在工作线程里跑，_current_task 是当前那一个任务的记录：
#   id：原请求的 id；method：方法名；thread：工作线程；
#   stop_event：停止标志（工作线程里的各步轮询它）；
#   finished：工作线程结束时置位；partial：半成品信息（写了几帧、
#   在哪个目录），停了之后回给界面，写清“不完整”。
_task_lock = threading.Lock()
_current_task = None
_current_proc = None  # 正在跑的任意长任务子进程（runner / ffmpeg）
_current_proc_lock = threading.Lock()
LONG_METHODS = {"importVideo", "sam2Track", "matanyone2Matte",
                "corridorKeyMatte",
                "vitmatteRefine", "applyRefined", "export",
                # 节点化（第一阶段）：导入节点 + 四个色彩节点也是长任务，
                # 同样互斥/可停/可暂停，进度带 node_id。
                "loaderNode", "colorCorrector", "ocioColorSpace",
                 "gamut", "colorSpace", "merge", "polygonMask",
                 "ellipseMask", "rectangleMask", "cleanPlate", "modelNode",
                 # Roto 画笔：分段传播 + 冻结都是长任务（可停/可暂停）。
                 # 边缘收缩/扩张逐帧形态学也是长任务。
                 "rotoBrush", "rotoBrushFreeze", "erodeDilate",
                 "deltaKeyer",
                 # 样本训练/推理：长任务互斥、暂停/取消、进度带 node_id。
                 "copycatTrain", "copycatInference"}


_current_runner = None  # 正在跑的 runner 子进程（关桥时要一起杀掉，别留孤儿占 GPU）
_current_runner_lock = threading.Lock()


def _stop_requested():
    with _task_lock:
        task = _current_task
        return task is not None and task["stop_event"].is_set()


def _set_partial(**kwargs):
    """工作线程更新半成品信息（写了几帧、在哪），停了之后回给界面。"""
    with _task_lock:
        task = _current_task
        if task is not None:
            task["partial"].update(kwargs)


def _task_partial_snapshot():
    with _task_lock:
        task = _current_task
        return dict(task["partial"]) if task is not None else {}


def _check_stop(label="任务"):
    """各步轮询：暂停时在这里等（桥内步骤的真暂停），点了停止就抛
    TASK_STOPPED，别继续往下写。等的时候每 0.1 秒看一次停止标志，
    暂停中点停止也能立刻走（do_stop_task 会先清暂停再杀子进程）。"""
    import time
    while True:
        with _task_lock:
            task = _current_task
        if task is None or not task.get("paused"):
            break
        if task["stop_event"].is_set():
            break
        time.sleep(0.1)
    if _stop_requested():
        raise BridgeError(
            "TASK_STOPPED",
            "已停止：%s被用户停掉了，未完成的部分不算成功。\n"
            "之前写出的文件还在原地，但不完整，不能当正式结果用；"
            "想继续就重新点开始跑一遍。" % label)


def _register_proc(proc):
    with _current_proc_lock:
        global _current_proc
        _current_proc = proc


def _unregister_proc(proc):
    with _current_proc_lock:
        global _current_proc
        if _current_proc is proc:
            _current_proc = None


def _kill_current_proc():
    """杀正在跑的长任务子进程：先 terminate，等 3 秒，不死再 kill。"""
    with _current_proc_lock:
        proc = _current_proc
    if proc is not None and proc.poll() is None:
        try:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=3)
        except Exception:
            pass


def _run_interruptible(cmd, timeout=3600, label="任务"):
    """跑一个 ffmpeg 之类的长命令，能被停止打断。
    以前 subprocess.run 一跑就是几十分钟，停按钮按了也没用。
    返回 CompletedProcess；被停时抛 TASK_STOPPED。"""
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True,
                            encoding="utf-8", errors="replace")
    _register_proc(proc)
    if _task_paused():
        # 暂停抢在子进程起来之前点了：新起的子进程也要冻住，
        # 不然界面说暂停了、后台还在跑。
        _suspend_child(proc.pid)
    try:
        import time
        waited = 0.0
        while True:
            try:
                out, err = proc.communicate(timeout=0.2)
                return subprocess.CompletedProcess(cmd, proc.returncode, out, err)
            except subprocess.TimeoutExpired:
                waited += 0.2
                if _stop_requested():
                    _kill_current_proc()
                    raise BridgeError(
                        "TASK_STOPPED",
                        "已停止：%s被用户停掉了，未完成的部分不算成功。" % label)
                # 暂停时不计超时：runner 被 SIGSTOP 冻住了，时间在走、
                # 活没干，暂停 10 分钟不能算成“跑了 10 分钟没完”。
                if _task_paused():
                    waited -= 0.2
                if waited >= timeout:
                    _kill_current_proc()
                    raise BridgeError(
                        "RUNNER_FAILED",
                        "%s跑了 %d 秒还没完，已停掉。" % (label, timeout))
    finally:
        _unregister_proc(proc)



def current_stop_event():
    """当前长任务的停止标志（导出逐帧查它）；没任务在跑回 None。"""
    with _task_lock:
        task = _current_task
        return task["stop_event"] if task is not None else None


def current_task():
    """当前长任务记录（没跑回 None）。只读，不改状态。"""
    with _task_lock:
        return _current_task


def emit_progress(task_label, frame, total, node_id="", **detail):
    """发 taskProgress 事件（桥内逐帧步骤用）。node_id 没传时从当前
    长任务记录里取（params 的 node_id 已由 try_start_task 记下），
    这样 runner/导出等老路径不用改调用方式也能带上节点。"""
    if not node_id:
        with _task_lock:
            current = _current_task
        node_id = current.get("node_id", "") if current else ""
    data = {"task": task_label, "frame": frame, "total": total,
            "percent": round(frame / total * 100, 1) if total else 0}
    if node_id:
        data["node_id"] = node_id
    data.update(detail)
    _emit({"event": "taskProgress", "data": data})


def try_start_task(req_id, method, node_id=None):
    """占一个长任务位：没任务在跑就建一条记录并返回；已有任务在跑回 None。
    mattebox_bridge.py 的 main() 用它，免得直接改 _current_task 全局。"""
    global _current_task
    with _task_lock:
        if _current_task is not None:
            if not _current_task["finished"].is_set():
                return None
            # 第 27 轮补（防御）：finished 已置位但槽还没清时也算空着。
            # 正常路径下 _run_task 是先清槽再发回包（见 mattebox_bridge.py），
            # 到这里时槽应该是空的；这行只是兜底——万一有别的路只置了
            # finished 没清槽，也别把新请求误报成 TASK_ALREADY_RUNNING。
            # finish_task 只清自己的那条，不会误清新任务。
            _current_task = None
        task = {"id": req_id, "method": method, "thread": None,
                # 节点化：params 传了 node_id 就记在这里，taskProgress
                # 事件透传它，界面靠它把进度画到对应节点上。
                "node_id": node_id or "",
                "paused": False,
                "stop_event": threading.Event(),
                "finished": threading.Event(), "partial": {},
                # D-6：工作线程结束时写 outcome（ok/stopped/error），
                # do_stop_task 在 join 之后复查它——任务自然跑完的那一瞬
                # 间点停止，不能既回“已完成”又回“已停止”两份矛盾回包。
                "outcome": None}
        _current_task = task
        return task


def finish_task(task):
    """工作线程收尾：置 finished，清掉 _current_task（只清自己的那条）。"""
    global _current_task
    task["finished"].set()
    with _task_lock:
        if _current_task is task:
            _current_task = None


def _kill_current_runner():
    """桥退出/被杀时，把正在跑的 runner 也杀掉：以前只杀桥进程，
    runner（torch/ffmpeg，最长 1 小时）会留下来继续占显存、继续写文件。"""
    with _current_runner_lock:
        proc = _current_runner
    if proc is not None and proc.poll() is None:
        try:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)
        except Exception:
            pass
    _kill_current_proc()


def _on_signal(signum, frame):  # noqa: ARG001
    _kill_current_runner()
    sys.exit(0)


try:
    signal.signal(signal.SIGTERM, _on_signal)
    signal.signal(signal.SIGINT, _on_signal)
except (ValueError, OSError, AttributeError):
    pass
atexit.register(_kill_current_runner)


def run_runner(module, payload, expected_frames=None, expected_size=None):
    # expected_frames/expected_size：调用方按输入算出的期望帧数与
    # 尺寸 (宽, 高)。runner 少交帧、交错尺寸以前都放行（只查
    # fg/alpha 彼此帧数与同路尺寸一致），下游才错位。
    """调 modules/<module>/runner.py 子进程，传 JSON，收 JSON。
    runner 说 ok:true 也要验：fg/alpha/mask 列表是空的就等于没跑成，
    不能当成功回给界面。
    用 Popen 流式读输出：runner 在 stderr 打的 "PROGRESS <已跑> <总数> <任务>"
    会实时转成 taskProgress 事件发给界面（进度条不再全程 0% 跑完跳 100%）；
    stdout 里非 JSON 的行（库打的进度条之类）直接忽略，只取最后一行 JSON
    当结果——以前 subprocess.run + splitlines()[-1] 遇到库往 stdout 打
    进度条时，最后一行可能不是 JSON，会误报 RUNNER_BAD_OUTPUT。"""
    runner = os.path.join(module_dir(module), "runner.py")
    # R14-8：桥被任务管理器杀掉时，正在跑的 runner 成了孤儿，还在
    # 往同一个输出目录写文件；用户重开软件再跑，两个 runner 交错
    # 写同一批 mask/fg/alpha，拼出来是坏片。每个 runner 在输出目录
    # 留 .runner.pid：上一个还活着就拦下来讲清楚，死了的算陈旧锁，
    # 直接覆盖接着跑。
    pid_dir = payload.get("out_dir") or os.path.dirname(
        payload.get("out", "")) or "."
    pid_file = os.path.join(pid_dir, ".runner.pid")
    try:
        os.makedirs(pid_dir, exist_ok=True)
        if os.path.isfile(pid_file):
            # 身份核对（创建时间+镜像名）：进程已死或 pid 被别的
            # 程序复用都算残留锁，自动清理覆盖，绝不提示用户去
            # 任务管理器杀进程/手动删文件（2026-12-20 实测误判
            # svchost）。真有同身份 runner 在跑才拦。
            pid = pid_file_holder(pid_file)
            if pid:
                raise BridgeError(
                    "RUNNER_STILL_RUNNING",
                    "上一次的 %s 还在收尾（进程 %d），等它结束会自动"
                    "接着跑；也可以点节点上的取消停掉它。不用去任务"
                    "管理器杀进程。" % (module, pid))
    except BridgeError:
        raise
    except OSError:
        pass  # 锁文件写不进去不拦任务，runner 自己还会再报错
    global _current_runner
    proc = subprocess.Popen(
        [sys.executable, runner],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, text=True,
        encoding="utf-8", errors="replace")
    _register_proc(proc)
    if _task_paused():
        _suspend_child(proc.pid)  # 同 _run_interruptible：暂停后起的也冻
    write_pid_file(pid_file, proc.pid, module)
    with _current_runner_lock:
        _current_runner = proc
    stdout_lines = []
    stderr_tail = []

    def _drain(stream, is_stderr):
        for line in stream:
            if is_stderr:
                stderr_tail.append(line)
                if len(stderr_tail) > 200:
                    del stderr_tail[:-200]
                # runner 进度：stderr 打 "PROGRESS 12 240 sam2" 这种行，
                # 桥实时转成事件；库自己的日志行不转发，别刷爆界面。
                if line.startswith("PROGRESS "):
                    parts = line.split()
                    try:
                        done = int(parts[1])
                        total = int(parts[2])
                        task = parts[3] if len(parts) > 3 else module
                        detail = {}
                        if module == 'sam2' and len(parts) >= 6:
                            index = int(parts[4])
                            detail = dict(source_frame=index, reverse=bool(int(parts[5])),
                                          mask=os.path.join(pid_dir, 'mask_%04d.png' % index))
                        elif len(parts) > 4:
                            # PROGRESS 扩展：第 5 个 token 是阶段文案
                            # （如 CorridorKey 2.0 的 预处理·第一阶段），
                            # 界面状态栏靠 data.stage 显示；elapsed=<秒>
                            # 一并透传。老 runner 没这俩 token，不受影响。
                            detail = {"stage": parts[4]}
                            for token in parts[5:]:
                                if token.startswith("elapsed="):
                                    detail["elapsed_sec"] = float(
                                        token.split("=", 1)[1])
                        emit_progress(task, done, total, **detail)
                    except (ValueError, IndexError):
                        pass
            else:
                stdout_lines.append(line)
                # R11-4：stderr 只留最后 200 行，stdout 却全留着——
                # 库往 stdout 打几个小时日志会把内存吃光。
                # 结果 JSON 是 runner 最后打的那行，只留最后 500 行
                # 完全够找它（倒序找第一个能解析的 JSON 行）。
                if len(stdout_lines) > 500:
                    del stdout_lines[:-500]

    try:
        try:
            proc.stdin.write(json.dumps(payload))
            proc.stdin.close()
        except BrokenPipeError:
            # R11-5：runner 启动就炸了（比如没装 torch，import 就报错），
            # stdin 已经断了——别在这里报含糊的 Broken pipe，
            # 让下面按 returncode 走，把 runner 的 stderr 原样报给用户。
            pass
        t_out = threading.Thread(target=_drain, args=(proc.stdout, False), daemon=True)
        t_err = threading.Thread(target=_drain, args=(proc.stderr, True), daemon=True)
        t_out.start()
        t_err.start()
        try:
            # 轮询等 runner：一次只等 0.2 秒，中间看停止标志。
            # 以前 proc.wait(timeout=3600) 一等就是 1 小时，停按钮
            # 按了也得等它自己跑完，根本停不了。
            import time
            waited = 0.0
            while True:
                try:
                    proc.wait(timeout=0.2)
                    break
                except subprocess.TimeoutExpired:
                    waited += 0.2
                    if _stop_requested():
                        _kill_current_proc()
                        _set_partial(runner=module, stopped=True)
                        raise BridgeError(
                            "TASK_STOPPED",
                            "已停止：%s被用户停掉了。\n"
                            "runner 进程已杀掉，之前写出的文件还在输出目录里，"
                            "但不完整，不能当正式结果用；想继续就重新点开始。"
                            % module)
                    # 暂停时不计超时（同 _run_interruptible：冻住的时间不算跑的时间）。
                    if _task_paused():
                        waited -= 0.2
                    if waited >= 3600:
                        proc.kill()
                        raise BridgeError("RUNNER_FAILED",
                                          "模块 %s 跑了 1 小时还没完，已停掉。\n"
                                          "换个小一点的 max-size 或切短一点再试。" % module)
        except BridgeError:
            # 停止时 drain 线程还在读已死的管道：先等它们收尾，
            # 再把 TASK_STOPPED 原样抛上去，别被 finally 盖掉。
            t_out.join(timeout=5)
            t_err.join(timeout=5)
            raise
        t_out.join(timeout=5)
        t_err.join(timeout=5)
    finally:
        _unregister_proc(proc)
        with _current_runner_lock:
            if _current_runner is proc:
                _current_runner = None
        # R14-8：runner 跑完（成功/失败/超时都算）就把 pid 锁清掉，
        # 不然下次跑会被自己的旧锁拦住。
        try:
            if read_pid_file(pid_file).get("pid") == proc.pid:
                os.remove(pid_file)
        except OSError:
            pass
    if _stop_requested():
        raise BridgeError('TASK_STOPPED', '已停止。')
    if proc.returncode != 0:
        err = "".join(stderr_tail).strip()[-800:] or "".join(stdout_lines).strip()[-800:]
        raise BridgeError("RUNNER_FAILED",
                          "模块 %s 跑失败了：\n%s" % (module, err or "没有报错信息"))
    # B-S3：结果行必须带 ok 字段才认——以前倒序找第一个能解析的
    # JSON 行，库打的一行 {"progress": ...} 也会被当成结果，
    # runner 明明没说 ok，桥却拿着它当成功（或报含糊的错）。
    # 没有任何一行带 ok，就报 RUNNER_BAD_OUTPUT。
    result = None
    for line in reversed(stdout_lines):
        line = line.strip()
        if not line:
            continue
        try:
            parsed = json.loads(line)
        except ValueError:
            continue  # 不是 JSON 的行（库打的日志）直接跳过，别误报
        if isinstance(parsed, dict) and "ok" in parsed:
            result = parsed
            break
    if not isinstance(result, dict):
        raise BridgeError("RUNNER_BAD_OUTPUT",
                          "模块 %s 的输出里没有带 ok 的结果行（最后一行 JSON 不是"
                          "结果）：stdout 尾部是 %r，请看日志。"
                          % (module, "".join(stdout_lines[-3:]).strip()[-300:]))
    if result.get("ok") is False:
        # runner 明确说失败了（即使退出码是 0）：别包一层 ok:true 回给界面，
        # 否则界面会当成功处理，后面全是错的。
        raise BridgeError(
            "RUNNER_FAILED",
            "模块 %s 报错了：\n%s" % (module, result.get("error") or result))
    if result.get("ok") is not True:
        # ok 是 "true"/1 这种非布尔值以前直接当成功回给界面，
        # 输出列表也不验。runner 协议写死 ok 必须是布尔 true。
        raise BridgeError(
            "RUNNER_BAD_OUTPUT",
            "模块 %s 的结果行 ok 不是 true（收到的是 %r），"
            "不能当成功。请看桥日志。" % (module, result.get("ok")))
    # 输出列表必须真有文件：以前 masks="x" 这种非列表、或列表里
    # 指着不存在的文件，也能当成功，下游才炸/拿空序列跑。
    routes = {"sam2": ("masks",), "matanyone2": ("fg", "alpha"),
              "corridorkey": ("fg", "alpha"),
              "rvm": ("fg", "alpha"), "vitmatte": ("alpha",)}.get(module, ())
    route_files = {}
    route_sizes = {}
    for route in routes:
        files = result.get(route)
        if isinstance(files, str):
            files = [files]
        if (not isinstance(files, list) or not files
                or not all(isinstance(f, str) and os.path.isfile(f)
                           for f in files)):
            raise BridgeError(
                "RUNNER_EMPTY_RESULT",
                "模块 %s 说跑完了，但 %s 没产出可用文件（%r），"
                "这不算成功。请检查输入路径和模型，再看桥日志。"
                % (module, route, result.get(route)))
        # 文件在不等于文件对：坏图（文本改名）、同一文件重复
        # 记多次凑帧数，以前都当成功，下游才炸/全程错位
        # （第2轮假 runner 实测）。逐个真解码验 + 查重复 +
        # 同一路尺寸一致。
        # 路径规范化去重：同一文件用 ./x.png 与 x.png、符号链接
        # 等不同字符串重复凑帧数，以前 set(files) 查不出来。
        _canon = [os.path.normcase(os.path.realpath(f)) for f in files]
        if len(set(_canon)) != len(files):
            raise BridgeError(
                "RUNNER_EMPTY_RESULT",
                "模块 %s 交出的 %s 里有重复文件（同一帧记了多次），"
                "帧序不可信，不算成功。请看桥日志。" % (module, route))
        try:
            from PIL import Image
        except ImportError:
            Image = None
        if Image is not None:
            size = None
            for path in files:
                try:
                    with Image.open(path) as img:
                        img.load()
                        cur = img.size
                except Exception:
                    raise BridgeError(
                        "RUNNER_EMPTY_RESULT",
                        "模块 %s 交出的 %s 里有一帧读不出来：%s，"
                        "不算成功。请看桥日志。" % (module, route, path))
                if size is None:
                    size = cur
                elif cur != size:
                    raise BridgeError(
                        "RUNNER_EMPTY_RESULT",
                        "模块 %s 交出的 %s 帧尺寸不一致：%s 是 %dx%d，"
                        "前面的是 %dx%d，不算成功。"
                        % (module, route, path, cur[0], cur[1],
                           size[0], size[1]))
        route_files[route] = files
        route_sizes[route] = size
    if "fg" in route_files and "alpha" in route_files and \
            len(route_files["fg"]) != len(route_files["alpha"]):
        raise BridgeError(
            "RUNNER_EMPTY_RESULT",
            "模块 %s 交出的前景 %d 帧、alpha %d 帧，帧数对不上，"
            "不算成功。" % (module, len(route_files["fg"]),
                           len(route_files["alpha"])))
    if route_sizes.get("fg") is not None and \
            route_sizes.get("alpha") is not None and \
            route_sizes["fg"] != route_sizes["alpha"]:
        raise BridgeError(
            "RUNNER_EMPTY_RESULT",
            "模块 %s 交出的前景是 %dx%d、alpha 是 %dx%d，尺寸对不上，"
            "逐帧配对会错位，不算成功。请看桥日志。"
            % (module, route_sizes["fg"][0], route_sizes["fg"][1],
               route_sizes["alpha"][0], route_sizes["alpha"][1]))
    for route, files in route_files.items():
        if expected_frames is not None and len(files) != expected_frames:
            raise BridgeError(
                "RUNNER_EMPTY_RESULT",
                "模块 %s 交出的 %s 是 %d 帧，输入应有 %d 帧（少帧/"
                "多帧都算没跑对），不算成功。请看桥日志。"
                % (module, route, len(files), expected_frames))
        if expected_size is not None \
                and route_sizes.get(route) is not None \
                and tuple(route_sizes[route]) != tuple(expected_size):
            raise BridgeError(
                "RUNNER_EMPTY_RESULT",
                "模块 %s 交出的 %s 是 %dx%d，输入帧/关键帧是 %dx%d，"
                "尺寸对不上，不算成功。请看桥日志。"
                % (module, route, route_sizes[route][0],
                   route_sizes[route][1], expected_size[0],
                   expected_size[1]))
    return result




def _task_paused():
    with _task_lock:
        task = _current_task
        return bool(task is not None and task.get("paused"))


def _current_child_pid():
    """正在跑的 runner/ffmpeg 子进程 pid；没有回 0。"""
    with _current_runner_lock:
        proc = _current_runner
    if proc is None or proc.poll() is not None:
        with _current_proc_lock:
            proc = _current_proc
    if proc is None or proc.poll() is not None:
        return 0
    return proc.pid


def _suspend_child(pid):
    """冻住子进程树。返回 (ok, 中文原因)。
    Linux SIGSTOP 只发给子进程本身（runner 起的 ffmpeg 由 runner
    自己管；和以前行为一致）；Windows 冻整棵树（win_process）。"""
    if os.name == "nt":
        from win_process import suspend_process_tree
        return suspend_process_tree(pid)
    if not hasattr(signal, "SIGSTOP"):
        return False, "这个系统不支持暂停任务：想停就点“取消”，取消后重跑要从头来。"
    try:
        os.kill(pid, signal.SIGSTOP)
    except ProcessLookupError:
        return False, "子进程已经退出了，任务可能刚跑完，等一下看结果。"
    except PermissionError:
        return False, "权限不足，暂停不了子进程：直接点“取消”停掉任务。"
    except OSError as e:
        return False, "暂停子进程失败：%s。直接点“取消”停掉任务。" % e
    return True, ""


def _resume_child(pid):
    """解冻子进程树。返回 (ok, 中文原因)。"""
    if os.name == "nt":
        from win_process import resume_process_tree
        return resume_process_tree(pid)
    if not hasattr(signal, "SIGCONT"):
        return False, "这个系统不支持继续任务。"
    try:
        os.kill(pid, signal.SIGCONT)
    except ProcessLookupError:
        return False, "子进程已经退出了，任务可能已经结束了。"
    except PermissionError:
        return False, "权限不足，继续不了子进程：点“取消”停掉任务再重跑。"
    except OSError as e:
        return False, "继续子进程失败：%s。点“取消”停掉任务再重跑。" % e
    return True, ""


def _signal_current_proc(sig):
    """兼容旧调用：给当前子进程发信号，返回 (ok, pid)。"""
    pid = _current_child_pid()
    if not pid:
        return False, 0
    try:
        os.kill(pid, sig)
    except OSError:
        return False, pid
    return True, pid


def do_pause_task(params):
    """暂停当前长任务（pauseTask）：真暂停，不是摆设。
    - 有 runner/ffmpeg 子进程：冻住整棵子进程树（Linux SIGSTOP，
      Windows NtSuspendProcess），显存/已写文件原样保留；
    - 桥进程内跑的步骤（导出写帧等）：置 paused，工作线程在
      _check_stop / 导出逐帧检查处等，点继续才往下走；
    - 冻失败（权限/已退出）：回 state:error + 中文原因，不假装暂停了。
    这不是断点续跑：恢复后从冻住的那一刻继续，不用重头来。"""
    with _task_lock:
        task = _current_task
    if task is None:
        return {"paused": False, "state": "idle", "task": None,
                "message": "当前没有正在跑的任务，不用暂停。"}
    if task["finished"].is_set():
        return {"paused": False, "state": "finished",
                "task": task["method"], "message": "任务已经跑完了，不用暂停。"}
    if task.get("paused"):
        return {"paused": True, "state": "paused", "task": task["method"],
                "message": "任务已经暂停了，点“继续”接着跑。"}
    pid = _current_child_pid()
    if pid:
        ok, why = _suspend_child(pid)
        if not ok:
            return {"paused": False, "state": "error",
                    "task": task["method"], "message": why}
    with _task_lock:
        task["paused"] = True
        task["paused_pid"] = pid
    return {"paused": True, "state": "paused", "task": task["method"],
            "message": "已暂停：%s 冻住了，点“继续”接着跑。" % task["method"]}


def do_resume_task(params):
    """继续被暂停的任务（resumeTask）：解冻子进程树 + 放行桥内步骤。
    解冻失败不清除 paused 标志（任务还冻着，不能报“已继续”）。"""
    with _task_lock:
        task = _current_task
    if task is None:
        return {"resumed": False, "state": "idle", "task": None,
                "message": "当前没有正在跑的任务，不用继续。"}
    if task["finished"].is_set():
        return {"resumed": False, "state": "finished",
                "task": task["method"], "message": "任务已经跑完了，不用继续。"}
    if not task.get("paused"):
        return {"resumed": False, "state": "running", "task": task["method"],
                "message": "任务没有暂停，正在跑。"}
    pid = task.get("paused_pid") or _current_child_pid()
    if pid:
        ok, why = _resume_child(pid)
        if not ok:
            # 子进程已退出：任务自己会收尾，清掉暂停别卡住工作线程。
            if "已经退出" in why:
                with _task_lock:
                    task["paused"] = False
                    task["paused_pid"] = 0
                return {"resumed": False, "state": "idle",
                        "task": task["method"], "message": why}
            return {"resumed": False, "state": "error",
                    "task": task["method"], "message": why}
    with _task_lock:
        task["paused"] = False
        task["paused_pid"] = 0
    return {"resumed": True, "state": "running", "task": task["method"],
            "message": "已继续：%s 从暂停的地方接着跑。" % task["method"]}


def do_stop_task(params):
    """停掉当前正在跑的长任务（stopTask）。
    界面上的“停止”按钮调它。流程：置停止标志 → 杀 runner/ffmpeg
    子进程 → 等工作线程收尾（最多 10 秒）。
    - 没任务在跑：不算错，回 stopped:false + state:idle，界面直接提示。
    - 任务已经跑完了：回 state:finished，不用停。
    - 10 秒还没停下来：回 stopped:false + state:stopping，别假装停了；
      界面收到这个也要解开导航（见 C++ 侧的 failsafe），任务自己跑完
      之后回包会被客户端丢掉（m_timedOutId）。
    下载不在这里停：下载是后台线程，有自己的 cancelDownload。"""
    global _current_task
    with _task_lock:
        task = _current_task
    if task is None:
        return {"stopped": False, "state": "idle", "task": None,
                "message": "当前没有正在跑的任务，不用停。"}
    if task["finished"].is_set():
        return {"stopped": False, "state": "finished",
                "task": task["method"],
                "message": "任务已经跑完了，不用停。"}
    # D-5：thread 是 None 说明工作线程还没赋上去（刚占位、还没开始跑），
    # 根本没有东西可停——以前直接回 stopped:true 谎报“已停止”，
    # 还占着任务位不放。清掉这条占位记录，回 idle，别谎报。
    thread = task.get("thread")
    if thread is None:
        task["finished"].set()
        with _task_lock:
            if _current_task is task:
                _current_task = None
        return {"stopped": False, "state": "idle", "task": task["method"],
                "message": "任务还没真正开始跑，不用停。"}
    task["stop_event"].set()
    # 暂停中的任务要先解冻再杀：被冻住的进程收不到 SIGTERM（Linux），
    # Windows 挂起的进程 terminate 虽然能杀，解冻后收尾更干净；
    # 桥内步骤也靠清掉 paused 才能从 _check_stop 的等待里出来。
    if task.get("paused"):
        pid = task.get("paused_pid") or _current_child_pid()
        if pid:
            _resume_child(pid)
        with _task_lock:
            task["paused"] = False
            task["paused_pid"] = 0
    _kill_current_proc()
    thread.join(timeout=10)
    partial = dict(task["partial"])
    if thread.is_alive():
        # D-12：半成品位置没写进 partial 就别提位置——以前默认写
        # “半成品在输出目录里”，没半成品也谎称有。
        _out = partial.get("out_dir") or partial.get("frame_dir") or ""
        _msg = ("已发停止信号，但任务 10 秒内还没停下来："
                "runner 可能正在写一个大文件。导航已解开，任务跑完"
                "之后不用管它。")
        if _out:
            _msg += "半成品在 %s 里，不完整，别当正式结果用。" % _out
        return {"stopped": False, "state": "stopping",
                "task": task["method"], "partial": partial,
                "message": _msg}
    # D-6：join 之后复查——工作线程可能在停止信号到达之前就自然
    # 跑完了（outcome 是 ok/error），那就回“已完成”，别回“已停止”。
    # 两份回包（一份成功、一份已停止）不能同时发给界面。
    if task.get("outcome") in ("ok", "error"):
        return {"stopped": False, "state": "finished",
                "task": task["method"], "partial": partial,
                "message": "任务已经跑完了，不用停。"}
    out = partial.get("out_dir") or partial.get("frame_dir") or ""
    msg = "已停止：%s没跑完。" % task["method"]
    if out:
        msg += "之前写出的文件还在 %s 里，但不完整，不能当正式结果用；" % out
    msg += "想继续就重新点开始跑一遍。"
    return {"stopped": True, "state": "stopped", "task": task["method"],
            "partial": partial, "message": msg}
