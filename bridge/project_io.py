# -*- coding: utf-8 -*-
"""工程文件保存/打开（saveProject / loadProject 桥方法）。

工程格式是 JSON（扩展名 .mattebox.json，自动保存加 .autosave 后缀），
结构由 C++ 图模型 toJson 产出（docs/NODE_DESIGN.md 写死格式）：
  {"format": "mattebox-project", "version": 1,
   "graph": {"nodes": [...], "connections": [...], "frames": [...],
             "settings": {...}},
   "timeline": {...}, "viewer": {...}}
桥只做三件事：校验结构（中文报错，说清哪错）、原子写盘（临时文件+
改名，写一半断电不毁原工程）、打开时检查节点结果文件还在不在
（不在的进 warnings 并把该节点状态标回 dirty，不假装结果还在）。
图语义校验 C++ 图模型做一份，桥在存/读时也做一道兜底（成环、
假端口、重复输入口）：工程文件可能被手改/损坏，不能只靠界面。
"""
from __future__ import annotations

import json
import os
import tempfile

from common import BridgeError, _check_str

PROJECT_FORMAT = "mattebox-project"
PROJECT_VERSION = 1
# 与 C++ node_types.h 注册表一致；加新节点类型时两边一起加
# （设计文档「扩展新节点」清单里写了这一步）。
KNOWN_NODE_TYPES = {
    "loader", "select", "matte", "corridorkey", "refine", "export",
    "colorCorrector", "ocioColorSpace", "gamut", "colorSpace", "merge",
    "polygon", "ellipse", "rectangle", "cleanplate", "rotoBrush",
    "autoMatte", "refFrame", "inpaint",
    "erodeDilate", "copycatTrain", "copycatInference", "deltaKeyer",
}
NODE_STATES = {"idle", "dirty", "running", "done", "failed", "paused"}
# 规模上限：坏/恶意工程几十万节点会让界面建图卡死爆内存，
# 正常工程远到不了这个量级，超限中文拒绝而不是硬开。
MAX_NODES = 5000
MAX_CONNECTIONS = 20000
MAX_FRAMES = 1000
MAX_OUTPUT_FILES = 200000
MAX_PROJECT_BYTES = 64 * 1024 * 1024
# 与 C++ node_types.h 注册表一致（docs/NODE_DESIGN.md 节点表）：
# 类型 -> (输入口, 输出口)。桥侧兜底查假端口/方向反/重复输入口。
NODE_PORTS = {
    "loader": ({"effect_mask"}, {"image", "alpha"}),
    "select": ({"image", "mask", "effect_mask"}, {"mask"}),
    "matte": ({"image", "mask", "effect_mask"}, {"fg", "alpha"}),
    "corridorkey": ({"image", "mask", "effect_mask"}, {"fg", "alpha"}),
    "refine": ({"image", "mask", "effect_mask"}, {"fg", "alpha"}),
    "export": ({"fg", "alpha"}, {"image"}),
    "colorCorrector": ({"image", "match_reference", "effect_mask",
                        "match_mask"}, {"image"}),
    "ocioColorSpace": ({"image", "effect_mask"}, {"image"}),
    "gamut": ({"image", "effect_mask"}, {"image"}),
    "colorSpace": ({"image", "effect_mask"}, {"image"}),
    "merge": ({"background", "foreground", "effect_mask"}, {"image"}),
    "polygon": ({"effect_mask"}, {"mask"}),
    "ellipse": ({"effect_mask"}, {"mask"}),
    "rectangle": ({"effect_mask"}, {"mask"}),
    "cleanplate": ({"image", "garbage_mask", "effect_mask"}, {"image"}),
    "rotoBrush": ({"image"}, {"fg", "alpha"}),
    "autoMatte": ({"image", "background", "effect_mask"}, {"fg", "alpha"}),
    "refFrame": ({"image", "effect_mask"}, {"fg", "alpha"}),
    "inpaint": ({"image", "mask", "effect_mask"}, {"image"}),
    "erodeDilate": ({"fg", "alpha", "strength", "effect_mask"},
                    {"fg", "alpha"}),
    "copycatTrain": ({"image", "ground_truth", "preview"}, set()),
    "copycatInference": ({"image", "effect_mask"}, {"fg", "alpha"}),
    "deltaKeyer": ({"image", "clean_plate", "garbage_mask", "solid_mask",
                    "effect_mask"}, {"fg", "alpha"}),
}


def _fail(message):
    raise BridgeError("PROJECT_INVALID", message)


def _check_finite(value, where):
    """工程里不许有 NaN/无穷大：json.dumps 默认会写出字面 NaN，
    存出来是坏工程（严格 JSON 解析器读不了）。保存前/打开后都查，
    指明是哪个字段。迭代遍历+深度上限：手改工程嵌套几千层时
    以前递归爆栈 RecursionError 冒泡成内部错误。"""
    import math
    stack = [(value, where, 0)]
    while stack:
        item, at, depth = stack.pop()
        if depth > 200:
            _fail("工程嵌套太深（超过 200 层）：%s。文件可能损坏，"
                  "正常工程不会嵌这么深。" % at)
        if isinstance(item, float):
            if not math.isfinite(item):
                _fail("工程里有非有限数字（NaN/无穷大）：%s 是 %r。"
                      "把这个参数改成正常数字再保存。" % (at, item))
        elif isinstance(item, int) and not isinstance(item, bool):
            # 10**400 这种整数 JSON 能写、界面（double）读不了，
            # 存出来是打不开/读错的工程；2^53 以上整数 double
            # 也表示不准。手改工程才会有，当场中文拒绝。
            if abs(item) > 2 ** 53:
                _fail("工程里有太大的整数：%s 是 %r，超过了能准确"
                      "保存的范围。把这个参数改成正常数字再保存。"
                      % (at, item))
        elif isinstance(item, str):
            # 孤立代理字符（\ud800 这类）写不进 UTF-8 文件，
            # 以前保存时 UnicodeEncodeError 英文崩（第2轮实测）。
            try:
                item.encode("utf-8")
            except UnicodeEncodeError:
                _fail("工程里有写不进文件的坏字符：%s。文件可能"
                      "损坏，删掉这段文字再保存。" % at)
        elif isinstance(item, dict):
            for key, sub in item.items():
                if isinstance(key, str):
                    stack.append((key, at + "（键名）", depth + 1))
                stack.append((sub, "%s.%s" % (at, key), depth + 1))
        elif isinstance(item, list):
            for index, sub in enumerate(item):
                stack.append((sub, "%s[%d]" % (at, index), depth + 1))


def validate_project(project):
    """结构校验。返回归一化后的 project（补默认值），错了抛中文错。"""
    if not isinstance(project, dict):
        _fail("工程内容必须是一个 JSON 对象，收到的是：%s"
              % type(project).__name__)
    if project.get("format") != PROJECT_FORMAT:
        _fail("这不是 MatteBox 工程文件（format 是 %r，应该是 %r）。"
              "检查是不是选错了文件。" % (project.get("format"), PROJECT_FORMAT))
    version = project.get("version")
    if not isinstance(version, int) or isinstance(version, bool):
        _fail("工程文件缺少版本号（version），文件可能损坏或不是工程文件。")
    if version < 1:
        _fail("工程文件版本号不对（version=%d），文件可能损坏。只认 v1。"
              % version)
    if version > PROJECT_VERSION:
        _fail("工程文件是新版本（v%d）存的，这个 MatteBox 只认到 v%d。"
              "升级 MatteBox 再打开，别用旧版硬开。" % (version, PROJECT_VERSION))
    _check_finite(project, "project")
    graph = project.get("graph")
    if not isinstance(graph, dict):
        _fail("工程文件里没有 graph（节点图），文件可能损坏。")
    nodes = graph.get("nodes")
    if not isinstance(nodes, list):
        _fail("工程文件的 graph.nodes 必须是列表。")
    if len(nodes) > MAX_NODES:
        _fail("工程里有 %d 个节点，超过上限 %d 个。正常工程不会"
              "有这么多节点，文件可能损坏，已拒绝打开。"
              % (len(nodes), MAX_NODES))
    node_ids = set()
    node_types = {}
    for index, node in enumerate(nodes):
        if not isinstance(node, dict):
            _fail("第 %d 个节点不是对象，工程文件损坏。" % (index + 1))
        node_id = node.get("id")
        if not isinstance(node_id, str) or not node_id:
            _fail("第 %d 个节点没有 id，工程文件损坏。" % (index + 1))
        if node_id in node_ids:
            _fail("节点 id 重复：%s。工程文件损坏（两个节点同名），"
                  "没法打开。" % node_id)
        node_ids.add(node_id)
        node_type = node.get("type")
        node_types[node_id] = node_type
        if not isinstance(node_type, str) \
                or node_type not in KNOWN_NODE_TYPES:
            _fail("节点「%s」的类型不认识：%r。这个工程可能是新版本"
                  "MatteBox 存的（有新节点类型），升级后再打开。"
                  % (node.get("name") or node_id, node_type))
        if node.get("params") is not None \
                and not isinstance(node["params"], dict):
            _fail("节点「%s」的参数（params）必须是对象。"
                  % (node.get("name") or node_id))
        if node.get("outputs") is not None \
                and not isinstance(node["outputs"], dict):
            _fail("节点「%s」的结果（outputs）必须是对象。"
                  % (node.get("name") or node_id))
        outputs = node.get("outputs")
        if isinstance(outputs, dict):
            total_files = sum(
                len(entry.get("files") or [])
                for entry in outputs.values()
                if isinstance(entry, dict)
                and isinstance(entry.get("files"), list))
            if total_files > MAX_OUTPUT_FILES:
                _fail("节点「%s」记了 %d 个结果文件，超过上限 %d，"
                      "工程文件可能损坏，已拒绝打开。"
                      % (node.get("name") or node_id, total_files,
                         MAX_OUTPUT_FILES))
        # 坐标钳 ±1e6 与 C++ pointFromJson 一致（桥 loadProject
        # 返回的工程也不能带 1e300 坐标飞到无穷远）。
        for _axis in ("x", "y"):
            _v = node.get(_axis)
            if isinstance(_v, (int, float)) \
                    and not isinstance(_v, bool):
                node[_axis] = max(-1e6, min(1e6, float(_v)))
        state = node.get("state", "idle")
        if not isinstance(state, str) or state not in NODE_STATES:
            _fail("节点「%s」的状态不认识：%r。"
                  % (node.get("name") or node_id, state))
    connections = graph.get("connections", [])
    if not isinstance(connections, list):
        _fail("工程文件的 graph.connections 必须是列表。")
    if len(connections) > MAX_CONNECTIONS:
        _fail("工程里有 %d 条连线，超过上限 %d 条，文件可能"
              "损坏，已拒绝打开。" % (len(connections),
                                      MAX_CONNECTIONS))
    for index, conn in enumerate(connections):
        if not isinstance(conn, dict):
            _fail("第 %d 条连线不是对象，工程文件损坏。" % (index + 1))
        for side in ("from_node", "to_node"):
            if not isinstance(conn.get(side), str) \
                    or conn.get(side) not in node_ids:
                _fail("第 %d 条连线连到了不存在的节点：%r。"
                      "工程文件损坏。" % (index + 1, conn.get(side)))
        for side in ("from_port", "to_port"):
            if not isinstance(conn.get(side), str) or not conn.get(side):
                _fail("第 %d 条连线缺 %s，工程文件损坏。" % (index + 1, side))
        waypoints = conn.get("waypoints", [])
        if not isinstance(waypoints, list) or not all(
                isinstance(w, dict)
                and isinstance(w.get("x"), (int, float))
                and not isinstance(w.get("x"), bool)
                and isinstance(w.get("y"), (int, float))
                and not isinstance(w.get("y"), bool)
                for w in waypoints):
            _fail("第 %d 条连线的折点（waypoints）格式不对。" % (index + 1))
        for _w in waypoints:
            for _axis in ("x", "y"):
                _w[_axis] = max(-1e6, min(1e6, float(_w[_axis])))
    _validate_connections(connections, node_types)
    frames = graph.get("frames", [])
    if not isinstance(frames, list):
        _fail("工程文件的 graph.frames（框）必须是列表。")
    if len(frames) > MAX_FRAMES:
        _fail("工程里有 %d 个框，超过上限 %d 个，文件可能损坏，"
              "已拒绝打开。" % (len(frames), MAX_FRAMES))
    for frame in frames:
        if not isinstance(frame, dict):
            _fail("工程文件里有一个框不是对象，文件损坏。")
        node_ids_in_frame = frame.get("node_ids", [])
        if not isinstance(node_ids_in_frame, list):
            _fail("框「%s」的 node_ids 必须是列表。"
                  % (frame.get("name") or frame.get("id")))
        for member in node_ids_in_frame:
            if not isinstance(member, str) or member not in node_ids:
                _fail("框「%s」里有不存在的节点：%r。"
                      % (frame.get("name") or frame.get("id"), member))
    _settings = graph.get("settings")
    if isinstance(_settings, dict) \
            and isinstance(_settings.get("pan"), dict):
        for _axis in ("x", "y"):
            _v = _settings["pan"].get(_axis)
            if isinstance(_v, (int, float)) \
                    and not isinstance(_v, bool):
                _settings["pan"][_axis] = max(
                    -1e6, min(1e6, float(_v)))
    return project


def _validate_connections(connections, node_types):
    """桥侧图语义兜底：假端口、方向反、自连、重复线、同一输入口
    接两条线、成环——任一命中都 PROJECT_INVALID 中文说明。
    （端口类型兼容的细规则在 C++ 图模型，这里不重复那一份。）"""
    seen_inputs = {}
    seen_lines = set()
    edges = {}
    for index, conn in enumerate(connections):
        from_node, to_node = conn["from_node"], conn["to_node"]
        from_port, to_port = conn["from_port"], conn["to_port"]
        if from_node == to_node:
            _fail("第 %d 条连线把节点「%s」连回了自己（自连），"
                  "工程文件损坏。" % (index + 1, from_node))
        from_type, to_type = node_types[from_node], node_types[to_node]
        if from_port not in NODE_PORTS[from_type][1]:
            _fail("第 %d 条连线的出发口不对：节点「%s」（%s）没有"
                  "输出口「%s」（输出口只有：%s）。工程文件可能损坏"
                  "或被手改过。"
                  % (index + 1, from_node, from_type, from_port,
                     "、".join(sorted(NODE_PORTS[from_type][1]))))
        if to_port not in NODE_PORTS[to_type][0]:
            _fail("第 %d 条连线的到达口不对：节点「%s」（%s）没有"
                  "输入口「%s」（输入口只有：%s）。工程文件可能损坏"
                  "或被手改过。"
                  % (index + 1, to_node, to_type, to_port,
                     "、".join(sorted(NODE_PORTS[to_type][0]))))
        line = (from_node, from_port, to_node, to_port)
        if line in seen_lines:
            _fail("有重复连线：%s.%s → %s.%s 出现了两次，"
                  "工程文件损坏。" % line)
        seen_lines.add(line)
        target = (to_node, to_port)
        if target in seen_inputs:
            _fail("节点「%s」的输入口「%s」接了两条线（%s 和 %s），"
                  "一个输入口只能接一条。工程文件损坏，删掉多余的"
                  "连线再打开。"
                  % (to_node, to_port, seen_inputs[target], from_node))
        seen_inputs[target] = from_node
        edges.setdefault(from_node, []).append(to_node)
    # 成环检查（迭代 DFS，节点多也不爆递归）
    WHITE, GRAY, BLACK = 0, 1, 2
    color = {node_id: WHITE for node_id in node_types}
    for start in node_types:
        if color[start] != WHITE:
            continue
        stack = [(start, iter(edges.get(start, [])))]
        color[start] = GRAY
        path = [start]
        while stack:
            node, it = stack[-1]
            advanced = False
            for nxt in it:
                if color[nxt] == GRAY:
                    cycle = path[path.index(nxt):] + [nxt]
                    _fail("节点图成环了：%s。环里的节点互相等对方的"
                          "结果，跑不起来。删掉环里一条连线再打开。"
                          % " → ".join(cycle))
                if color[nxt] == WHITE:
                    color[nxt] = GRAY
                    stack.append((nxt, iter(edges.get(nxt, []))))
                    path.append(nxt)
                    advanced = True
                    break
            if not advanced:
                color[node] = BLACK
                stack.pop()
                path.pop()


_IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".bmp", ".tif", ".tiff",
               ".webp", ".gif"}


def _files_decodable(files):
    """结果文件抽查解码：坏图（文本改名/截断）以前只查存在，
    打开工程仍标 done，下游才炸。只解图片扩展名，抽首/中/尾
    三帧（全解码 250 帧要十几秒，还堵住 stop/pause 队列）；
    ProRes/MP4/EXR Pillow 解不出来，以前一律误标脏——这类
    只查存在且非空（存在已由调用方查）。Pillow 没装时无法
    验，不拦。"""
    images = [f for f in files
              if os.path.splitext(f)[1].lower() in _IMAGE_EXTS]
    for path in files:
        try:
            if os.path.getsize(path) == 0:
                return False
        except OSError:
            return False
    if not images:
        return True
    try:
        from PIL import Image
    except ImportError:
        return True
    # 逐帧验文件头（Image.open 只读头，不全解码）：中间坏帧
    # 以前抽样抽不到就标 done（第2轮实测 7 帧坏第2帧放行）。
    for path in images:
        try:
            with Image.open(path) as img:
                img.verify()
        except Exception:
            return False
    sample = {images[0], images[len(images) // 2], images[-1]}
    for path in sample:
        try:
            with Image.open(path) as img:
                img.load()
        except Exception:
            return False
    return True


def _result_warnings(project):
    """打开时查节点结果还在不在：done 节点的 outputs 路径没了就
    标回 dirty 并警告，不让界面拿着空槽当有结果。"""
    warnings = []
    for node in project["graph"]["nodes"]:
        if node.get("state") in ("running", "paused"):
            # 保存时正在跑/暂停的节点，打开后没有任务在跑：
            # 不能假装还在跑，标 dirty 让用户重跑。
            node["state"] = "dirty"
            warnings.append(
                "节点「%s」保存时是运行/暂停状态，打开后没有任务"
                "在跑，已标为需要重跑。"
                % (node.get("name") or node["id"]))
            continue
        if node.get("state") != "done":
            continue
        outputs = node.get("outputs")
        # outputs 里混着 node_id/out_dir/frame_count 等元数据字段
        # （build_outputs 的真实形状），只有 dict 且带 files 的
        # 才是结果路由；元数据当路由查会把已完成节点误标脏。
        routes = {route: entry for route, entry in outputs.items()
                  if isinstance(entry, dict) and "files" in entry} \
            if isinstance(outputs, dict) else {}
        if not routes and isinstance(outputs, dict) and node.get('type') == 'loader':
            image = outputs.get('image')
            source = image.get('source') if isinstance(image, dict) else None
            if isinstance(source, dict) and isinstance(source.get('path'), str):
                try:
                    if source.get('sequence'):
                        from source_sequence import checked_files
                        checked_files(source)
                        stamp = source['stamp']
                    else:
                        stamp = str(os.stat(source['path']).st_mtime_ns)
                    if (stamp == source.get('stamp') and source.get('id')
                            and source.get('frame_count') == image.get('frame_count')
                            and isinstance(image.get('frame_count'), int) and image['frame_count'] > 0):
                        continue
                except (OSError, BridgeError, KeyError):
                    pass
                node['state'] = 'dirty'
                warnings.append('原片文件已变化或找不到，请重新导入。')
                continue
        if not routes:
            # done 却没记任何结果：以前直接放行，界面拿空槽当有结果。
            node["state"] = "dirty"
            warnings.append(
                "节点「%s」标的是已完成，但工程里没记它的结果文件，"
                "已标为需要重跑。" % (node.get("name") or node["id"]))
            continue
        missing = []
        for route, entry in routes.items():
            files = entry.get("files") or []
            if not isinstance(files, list) or not all(
                    isinstance(f, str) for f in files):
                missing.append(route)
                continue
            frame_count = entry.get("frame_count")
            # 只查首帧不够：尾帧被删/帧数对不上时结果已经不完整，
            # 还标 done 会让下游拿半截序列跑。首尾+帧数都查。
            # frame_count 是 bool/小数/负数、或同一文件重复记
            # 多次凑帧数，都是坏记录，不能算 done（第2轮实测
            # 以前 frame_count=true/99.5、同一文件记 5 次都放行）。
            _canon = [os.path.normcase(os.path.realpath(f))
                      for f in files] if all(
                          isinstance(f, str) for f in files) else []
            if (not files
                    or not all(os.path.isfile(f) for f in files)
                    or len(set(_canon)) != len(files)
                    or not _files_decodable(files)
                    or (frame_count is not None and (
                        not isinstance(frame_count, int)
                        or isinstance(frame_count, bool)
                        or frame_count != len(files)))):
                missing.append(route)
        if missing:
            node["state"] = "dirty"
            warnings.append(
                "节点「%s」的结果文件不完整（%s：有帧缺失、帧数"
                "对不上或图片读不出来），已标为需要重跑。"
                % (node.get("name") or node["id"], "、".join(missing)))
    return warnings


def do_save_project(params):
    path = params.get("path", "")
    _check_str(path, "工程文件路径")
    if not path:
        raise BridgeError("PARAM_INVALID",
                          "没给工程文件路径（path），不知道存哪。")
    project = validate_project(params.get("project"))
    directory = os.path.dirname(os.path.abspath(path))
    try:
        os.makedirs(directory, exist_ok=True)
    except OSError as e:
        raise BridgeError("PROJECT_SAVE_FAILED",
                          "工程没存上：保存目录建不了（%s）：%s。"
                          "检查路径是不是指向了一个文件、目录"
                          "能不能写。" % (directory, e))
    try:
        text = json.dumps(project, ensure_ascii=False, indent=2,
                          allow_nan=False)
    except (ValueError, RecursionError):
        raise BridgeError(
            "PROJECT_INVALID",
            "工程里有非有限数字（NaN/无穷大）或嵌套太深，存出来"
            "会是坏工程，已取消保存。把参数改成正常数字再保存。")
    if len(text.encode("utf-8")) > MAX_PROJECT_BYTES:
        # 保存上限和打开上限同一个：以前 65MB 能存、打开被拒，
        # 等于存了个打不开的工程。保存前就拦，旧工程不动。
        raise BridgeError(
            "PROJECT_INVALID",
            "工程太大了（%.0f MB），超过上限 %d MB，存出来也打不开，"
            "已取消保存。检查是不是把大量结果文件清单/参数塞进了"
            "工程，精简后再保存。"
            % (len(text.encode("utf-8")) / 1048576,
               MAX_PROJECT_BYTES // 1048576))
    # 原子写：先写同目录临时文件，fsync 后改名覆盖。写一半断电/
    # 被杀，原工程还在。
    fd, tmp = tempfile.mkstemp(dir=directory, prefix=".mattebox-",
                               suffix=".tmp")
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as handle:
            handle.write(text)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp, path)
    except OSError as e:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise BridgeError("PROJECT_SAVE_FAILED",
                          "工程没存上：%s\n%s\n检查目录能不能写、"
                          "磁盘满没满。" % (path, e))
    return {"path": path, "bytes": len(text.encode("utf-8")),
            "node_count": len(project["graph"]["nodes"])}


def do_load_project(params):
    path = params.get("path", "")
    _check_str(path, "工程文件路径")
    if not path:
        raise BridgeError("PARAM_INVALID", "没给工程文件路径（path）。")
    if not os.path.isfile(path):
        raise BridgeError("FILE_NOT_FOUND",
                          "工程文件找不到：%s\n检查路径，或者它被"
                          "移动/改名了。" % path)
    if os.path.getsize(path) > MAX_PROJECT_BYTES:
        raise BridgeError(
            "PROJECT_INVALID",
            "工程文件有 %.0f MB，超过上限 %d MB。正常工程远没"
            "这么大，文件可能损坏或选错了文件，已拒绝打开。"
            % (os.path.getsize(path) / 1048576,
               MAX_PROJECT_BYTES // 1048576))
    try:
        with open(path, "r", encoding="utf-8-sig") as handle:
            project = json.load(
                handle,
                parse_constant=lambda name: (_ for _ in ()).throw(
                    ValueError("工程里有非有限数字 %s" % name)))
    except (ValueError, RecursionError) as e:
        raise BridgeError("PROJECT_INVALID",
                          "工程文件不是合法 JSON（或嵌套太深），"
                          "读不出来：%s\n%s\n"
                          "文件可能损坏；同目录下有 .autosave 自动"
                          "保存的话，可以试着打开那个。" % (path, e))
    except OSError as e:
        raise BridgeError("PROJECT_LOAD_FAILED",
                          "工程文件读不出来：%s\n%s" % (path, e))
    project = validate_project(project)
    warnings = _result_warnings(project)
    return {"path": path, "project": project, "warnings": warnings,
            "node_count": len(project["graph"]["nodes"])}
