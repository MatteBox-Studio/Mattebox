# -*- coding: utf-8 -*-
"""样本训练/样本推理（CopyCat 式）测试：合成小图真训练若干步。

覆盖：网络前向形状、三档参数量级、裁块、总步数公式、校验
报错路径、.mbcat 往返、续训、单帧与序列推理一致性、节点
注册完整性、工程存读样本帧往返。没装 torch 的环境跳过
真训练部分（桥在那种环境报 MODULE_NOT_INSTALLED，不假成功）。
"""
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "bridge"))

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import copycat_core as core  # noqa: E402
import copycat_nodes  # noqa: E402
import mattebox_bridge  # noqa: E402
from common import BridgeError  # noqa: E402
from project_io import KNOWN_NODE_TYPES  # noqa: E402
from task_control import LONG_METHODS  # noqa: E402

try:
    import torch  # noqa: F401
    HAS_TORCH = True
except Exception:  # noqa: BLE001
    HAS_TORCH = False


def write_pair(directory, index, size=128, shift=0):
    """绿底 + 红圆前景，alpha 是圆。shift 让每帧圆位置不同。"""
    os.makedirs(directory, exist_ok=True)
    yy, xx = np.mgrid[0:size, 0:size]
    cx, cy = size // 2 + shift, size // 2
    alpha = ((xx - cx) ** 2 + (yy - cy) ** 2
             <= (size // 4) ** 2).astype(np.float32)
    rgb = np.zeros((size, size, 3), dtype=np.uint8)
    rgb[..., 1] = 180  # 绿幕
    rgb[alpha > 0.5] = (200, 60, 50)
    Image.fromarray(rgb).save(
        os.path.join(directory, "image_%04d.png" % index))
    Image.fromarray((alpha * 255).astype(np.uint8)).save(
        os.path.join(directory, "alpha_%04d.png" % index))
    return rgb, alpha


class TestCopycatRegistration(unittest.TestCase):
    def test_bridge_methods(self):
        self.assertIn("copycatTrain", mattebox_bridge.METHODS)
        self.assertIn("copycatInference", mattebox_bridge.METHODS)
        self.assertIn("copycatInfo", mattebox_bridge.METHODS)
        self.assertIn("copycatTrain", LONG_METHODS)
        self.assertIn("copycatInference", LONG_METHODS)
        self.assertIn("copycatInfo", mattebox_bridge.READONLY_METHODS)
        # 推理单帧自动算，训练不许借预览通道。
        self.assertIn("copycatInference",
                      mattebox_bridge.NODE_PREVIEW_METHODS)
        self.assertNotIn("copycatTrain",
                         mattebox_bridge.NODE_PREVIEW_METHODS)

    def test_project_known_types(self):
        self.assertIn("copycatTrain", KNOWN_NODE_TYPES)
        self.assertIn("copycatInference", KNOWN_NODE_TYPES)

    def test_cpp_registry(self):
        path = os.path.join(
            ROOT, "ui_runtime", "cpp", "ui", "nodes", "node_types.h")
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        copycat_header = os.path.join(
            ROOT, "ui_runtime", "cpp", "ui", "nodes",
            "node_types_copycat.h")
        with open(copycat_header, encoding="utf-8") as fh:
            text += fh.read()
        for needle in ('"copycatTrain"', '"copycatInference"',
                       '"ground_truth"', '"preview"',
                       '"sample_frames"', '"epochs"', "10000",
                       '"crop_size"', "256", '"model_size"',
                       '"checkpoint_interval"',
                       '"contact_sheet_interval"',
                       '"multi_resolution"', '"model_file"',
                       '"keep_checkpoints"', "保留检查点",
                       '"optimize_speed_memory"',
                       "copycatTrainTabs"):
            self.assertIn(needle, text, needle)

    def test_total_steps_formula(self):
        self.assertEqual(core.total_steps(10000, 6, 8), 7500)
        self.assertEqual(core.total_steps(10, 2, 4), 5)
        self.assertEqual(core.total_steps(1, 2, 16), 1)

    def test_random_crop(self):
        rng = __import__("random").Random(1)
        rgb = np.zeros((64, 80, 3), dtype=np.uint8)
        alpha = np.zeros((64, 80), dtype=np.float32)
        crop_rgb, crop_alpha = core._random_crop(rng, rgb, alpha, 32)
        self.assertEqual(crop_rgb.shape, (32, 32, 3))
        self.assertEqual(crop_alpha.shape, (32, 32))
        # 图比裁块小：反射填充不崩。
        crop_rgb, crop_alpha = core._random_crop(rng, rgb, alpha, 128)
        self.assertEqual(crop_rgb.shape, (128, 128, 3))

    def test_predict_tile_size_and_starts(self):
        # 真实样本实测坑（2026-12-19 fat_mis）：推理块 1024
        # 会把人物右半身吃掉，448 块才对；边缘块必须完整
        # tile 大小贴齐，不能裁成小块改变尺度。
        self.assertEqual(core.PREDICT_TILE, 448)
        self.assertEqual(core.PREDICT_OVERLAP, 112)
        self.assertEqual(core._tile_starts(300), [0])
        self.assertEqual(core._tile_starts(448), [0])
        starts = core._tile_starts(1920)
        self.assertEqual(starts[0], 0)
        self.assertEqual(starts[-1], 1920 - 448)
        self.assertTrue(all(b - a <= 448 - 112
                            for a, b in zip(starts, starts[1:])))
        starts = core._tile_starts(1080)
        self.assertEqual(starts[-1], 1080 - 448)


@unittest.skipUnless(HAS_TORCH, "没装 PyTorch，跳过真训练")
class TestCopycatCore(unittest.TestCase):
    def test_forward_shape_and_sizes(self):
        import torch
        x = torch.zeros(2, 3, 64, 80)
        counts = {}
        for size in ("small", "medium", "large"):
            model = core.build_model(size)
            counts[size] = core.count_parameters(model)
            with torch.no_grad():
                y = model(x)
            self.assertEqual(tuple(y.shape), (2, 1, 64, 80))
        self.assertTrue(1_500_000 < counts["small"] < 3_000_000,
                        counts)
        self.assertTrue(5_000_000 < counts["medium"] < 10_000_000,
                        counts)
        self.assertTrue(11_000_000 < counts["large"] < 20_000_000,
                        counts)

    def test_model_file_round_trip_and_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            model = core.build_model("small")
            path = os.path.join(tmp, "m.mbcat")
            core.save_model(path, model, "small",
                            {"sample_frames": [0, 3], "step": 42})
            size, state, meta = core.load_model_file(path)
            self.assertEqual(size, "small")
            self.assertEqual(meta["sample_frames"], [0, 3])
            self.assertEqual(meta["step"], 42)
            self.assertTrue(state)
            with self.assertRaises(core.CopycatError) as ctx:
                core.load_model_file(os.path.join(tmp, "没有.mbcat"))
            self.assertEqual(ctx.exception.code, "FILE_NOT_FOUND")
            bad = os.path.join(tmp, "bad.mbcat")
            with open(bad, "wb") as fh:
                fh.write(b"not a model")
            with self.assertRaises(core.CopycatError) as ctx:
                core.load_model_file(bad)
            self.assertEqual(ctx.exception.code, "MODEL_CORRUPT")


@unittest.skipUnless(HAS_TORCH, "没装 PyTorch，跳过真训练")
class TestCopycatNodes(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = temp.name
        self.src = os.path.join(self.tmp, "src")
        for i in range(6):
            write_pair(self.src, i, shift=i * 4 - 10)

    def train_params(self, **over):
        params = {
            "node_id": "train-1", "node_name": "样本训练1",
            "out_dir": os.path.join(self.tmp, "train-out"),
            "image_pattern": os.path.join(self.src, "image_%04d.png"),
            "ground_truth_pattern": os.path.join(
                self.src, "alpha_%04d.png"),
            "sample_frames": [0, 2, 5],
            "epochs": 40, "crop_size": 64, "model_size": "small",
            "batch_size_type": "manual", "batch_size": 4,
            "checkpoint_interval": 10, "contact_sheet_interval": 10,
            "multi_resolution": True, "use_gpu": False,
        }
        # manual batch 4 > 3 pairs 会报错：默认用 auto，手动单独测。
        params["batch_size_type"] = "auto"
        params.update(over)
        return params

    def test_validation_errors(self):
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes.do_copycat_train(
                self.train_params(sample_frames=[0]))
        self.assertIn("至少 2 帧才能训练", ctx.exception.message)
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes.do_copycat_train(self.train_params(
                batch_size_type="manual", batch_size=4))
        self.assertIn("超过样本对数", ctx.exception.message)
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes.do_copycat_train(
                self.train_params(sample_frames=[0, 99]))
        self.assertIn("没有素材", ctx.exception.message)
        # 全黑 alpha 拦截。
        black = os.path.join(self.tmp, "black")
        os.makedirs(black)
        for i in range(6):
            Image.new("L", (128, 128), 0).save(
                os.path.join(black, "alpha_%04d.png" % i))
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes.do_copycat_train(self.train_params(
                ground_truth_pattern=os.path.join(
                    black, "alpha_%04d.png")))
        self.assertIn("全黑", ctx.exception.message)

    def test_train_infer_resume_consistency(self):
        result = copycat_nodes.do_copycat_train(self.train_params())
        self.assertTrue(os.path.isfile(result["model_file"]))
        self.assertTrue(os.path.isfile(result["latest_model_file"]))
        self.assertEqual(result["total_steps"],
                         core.total_steps(40, 3, result["batch_size"]))
        # 默认「保留检查点」关：contact 已清理，latest 还在。
        contact = result["outputs"]["copycat"]["contact_sheet"]
        self.assertEqual(contact, "")
        self.assertIn("已清理训练文件夹", result["message"])
        runs = result["outputs"]["copycat"]["runs"]
        self.assertEqual(len(runs), 1)
        loss = result["outputs"]["copycat"]["loss"]
        self.assertGreater(len(loss), 2)
        self.assertLess(loss[-1][1], loss[0][1])

        infer = {
            "node_id": "infer-1",
            "out_dir": os.path.join(self.tmp, "infer-out"),
            "image_pattern": os.path.join(self.src, "image_%04d.png"),
            "model_file": result["latest_model_file"],
            "use_gpu": False,
            "timeline_in": 0, "timeline_out": 5,
            "input_origins": {"image": 0},
        }
        seq = copycat_nodes.do_copycat_inference(dict(infer))
        self.assertEqual(seq["frame_count"], 6)
        fg_files = seq["outputs"]["fg"]["files"]
        alpha_files = seq["outputs"]["alpha"]["files"]
        self.assertEqual(len(fg_files), 6)
        self.assertEqual(len(alpha_files), 6)
        # alpha 合理：圆心近白、角落近黑。
        alpha = np.asarray(Image.open(alpha_files[2]).convert("L"),
                           dtype=np.float32) / 255.0
        self.assertGreater(alpha[64, 64], 0.7)
        self.assertLess(alpha[4, 4], 0.3)
        # fg 直通：RGB 和素材一致。
        fg = np.asarray(Image.open(fg_files[2]).convert("RGB"))
        src = np.asarray(Image.open(
            os.path.join(self.src, "image_0002.png")).convert("RGB"))
        self.assertTrue(np.array_equal(fg, src))

        # 单帧（预览口径）与序列同帧一致。
        single = copycat_nodes.do_copycat_inference(dict(
            infer, out_dir=os.path.join(self.tmp, "infer-single"),
            timeline_in=2, timeline_out=2))
        self.assertEqual(single["frame_count"], 1)
        single_alpha = np.asarray(
            Image.open(single["outputs"]["alpha"]["files"][0]).convert("L"),
            dtype=np.float32)
        self.assertTrue(np.array_equal(
            single_alpha,
            np.asarray(Image.open(alpha_files[2]).convert("L"), dtype=np.float32)))

        # 续训：加大轮数从检查点接着训，步数往前走。
        resumed = copycat_nodes.do_copycat_train(self.train_params(
            epochs=80, resume_training=True))
        self.assertGreater(resumed["step"], result["step"])
        runs = resumed["outputs"]["copycat"]["runs"]
        self.assertEqual(len(runs), 2)

        # 推理错误路径：模型文件缺失/损坏中文报错不假成功。
        with self.assertRaises(BridgeError):
            copycat_nodes.do_copycat_inference(dict(
                infer, model_file=os.path.join(self.tmp, "没有.mbcat")))
        with self.assertRaises(BridgeError):
            copycat_nodes.do_copycat_inference(dict(infer, model_file=""))

    def test_cleanup_switch_off_and_on(self):
        # 开关关（默认）：只删本次生成的中间检查点/contact，
        # latest+runs/state 留，目录里别人的文件不碰。
        data_dir = os.path.join(
            self.tmp, "train-out", "copycat", "样本训练1")
        os.makedirs(data_dir, exist_ok=True)
        sentinel = os.path.join(data_dir, "我自己的文件.txt")
        with open(sentinel, "w", encoding="utf-8") as fh:
            fh.write("别删")
        result = copycat_nodes.do_copycat_train(self.train_params())
        names = sorted(os.listdir(data_dir))
        self.assertIn("样本训练1_latest.mbcat", names)
        self.assertIn("runs.json", names)
        self.assertIn("copycat_state.json", names)
        self.assertIn("我自己的文件.txt", names)
        self.assertFalse(
            [n for n in names
             if n.endswith(".mbcat") and "_latest" not in n], names)
        self.assertFalse(
            [n for n in names if n.startswith("contact")], names)
        self.assertTrue(result["cleanup"]["deleted"])
        self.assertEqual(result["cleanup"]["failed"], [])
        # 开关开：检查点和 contact 全部保留。
        kept = copycat_nodes.do_copycat_train(self.train_params(
            out_dir=os.path.join(self.tmp, "train-keep"),
            keep_checkpoints=True))
        kept_dir = kept["data_dir"]
        kept_names = os.listdir(kept_dir)
        self.assertTrue(
            [n for n in kept_names
             if n.endswith(".mbcat") and "_latest" not in n],
            kept_names)
        self.assertTrue(
            [n for n in kept_names if n.startswith("contact")],
            kept_names)
        self.assertEqual(kept["cleanup"]["deleted"], [])
        self.assertIn("全部保留", kept["message"])

    def test_project_round_trip_sample_frames(self):
        import project_io
        graph = {
            "nodes": [
                {"id": "n1", "type": "copycatTrain", "name": "样本训练1",
                 "params": {"sample_frames": [0, 12, 25],
                            "epochs": 10000}},
                {"id": "n2", "type": "copycatInference",
                 "name": "样本推理1",
                 "params": {"model_file": "x.mbcat"}},
                {"id": "n3", "type": "loader", "name": "导入素材1",
                 "params": {}},
            ],
            "connections": [
                {"id": "c1", "from_node": "n3",
                 "from_port": "image", "to_node": "n2",
                 "to_port": "image", "waypoints": []},
            ],
        }
        # project_io 真校验：新节点类型+端口都认识。
        project_io.validate_project({
            "format": "mattebox-project", "version": 1,
            "graph": graph, "timeline": {}, "viewer": {}})
        text = json.dumps(graph, ensure_ascii=False)
        loaded = json.loads(text)
        self.assertEqual(
            loaded["nodes"][0]["params"]["sample_frames"], [0, 12, 25])

    def test_alpha_of_rgba_gray_ground_truth(self):
        # GUI 实测坑：灰度 alpha 序列被上游解成 RGBA、全不透明
        # alpha 通道时，真 alpha 在 RGB 灰度里，不能读成全白。
        gray = np.zeros((4, 4, 3), dtype=np.float32)
        gray[:, :2] = 1.0
        opaque = np.ones((4, 4), dtype=np.float32)
        alpha = copycat_nodes._alpha_of(gray, opaque)
        self.assertTrue(np.all(alpha[:, :2] > 0.99))
        self.assertTrue(np.all(alpha[:, 2:] < 0.01))
        # alpha 通道真有变化时优先用它。
        real = np.zeros((4, 4), dtype=np.float32)
        real[:, 2:] = 1.0
        alpha = copycat_nodes._alpha_of(gray, real)
        self.assertTrue(np.all(alpha[:, 2:] > 0.99))

    def test_source_video_accepts_copycat_ports(self):
        # GUI 实测坑：训练的 ground_truth/preview 口必须在
        # run_with_sources 白名单里，否则接视频源直接报错。
        import inspect

        import source_video
        text = inspect.getsource(source_video.run_with_sources)
        self.assertIn("'ground_truth'", text)
        self.assertIn("'preview'", text)



class TestSparseSamples(unittest.TestCase):
    """稀疏样本（只有 0/10/20… 帧的 alpha 文件夹）导入与取样。

    Hashimoto 实测坑：导入 6 帧 mask 报「缺少源第 1 帧」。
    缺帧必须明确是无样本：不报错、不写黑帧冒充、训练按
    帧号取样不错位、界面自动标记样本帧。"""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = temp.name

    def write_mask(self, folder, number, size=64, level=None,
                   prefix="fat_mis_MASK"):
        os.makedirs(folder, exist_ok=True)
        alpha = np.zeros((size, size), dtype=np.uint8)
        alpha[size // 4:3 * size // 4, size // 4:3 * size // 4] = \
            255 if level is None else level
        rgba = np.dstack([alpha, alpha, alpha,
                          np.full_like(alpha, 255)])
        Image.fromarray(rgba, "RGBA").save(os.path.join(
            folder, "%s%04d.png" % (prefix, number)))

    def test_sparse_folder_imports_without_missing_error(self):
        import source_video
        folder = os.path.join(self.tmp, "mask")
        for n in (0, 10, 20, 30, 40, 50):
            self.write_mask(folder, n)
        # 默认缺帧处理=fail 也不许拦稀疏样本。
        result = source_video.open_source(
            {"path": folder, "node_id": "loader-1"})
        self.assertTrue(result["sparse"])
        self.assertEqual(result["present_frames"],
                         [0, 10, 20, 30, 40, 50])
        self.assertEqual(result["frame_count"], 51)
        entry = result["outputs"]["image"]
        self.assertTrue(entry["sparse"])
        self.assertEqual(entry["present_frames"],
                         [0, 10, 20, 30, 40, 50])
        self.assertIn("自动", result["message"])
        reader = source_video.Reader(entry["source"])
        try:
            self.assertEqual(reader.image(10).size, (64, 64))
            with self.assertRaises(BridgeError) as ctx:
                reader.image(1)
            self.assertIn("没有样本", ctx.exception.message)
        finally:
            reader.close()

    def test_sparse_start_frame_nonzero_and_global_in(self):
        import source_video
        folder = os.path.join(self.tmp, "mask100")
        for n in (100, 110, 120):
            self.write_mask(folder, n, prefix="mask_")
        result = source_video.open_source(
            {"path": folder, "node_id": "loader-1",
             "global_in": 100})
        self.assertEqual(result["present_frames"], [100, 110, 120])
        self.assertEqual(result["outputs"]["origin"], 100)

    def test_dense_sequence_not_sparse(self):
        import source_video
        folder = os.path.join(self.tmp, "dense")
        for n in range(5):
            self.write_mask(folder, n, prefix="frame_")
        result = source_video.open_source(
            {"path": folder, "node_id": "loader-1"})
        self.assertFalse(result["sparse"])
        self.assertEqual(result["present_frames"], [0, 1, 2, 3, 4])
        self.assertEqual(result["frame_count"], 5)

    def test_sparse_import_errors_are_chinese(self):
        import source_video
        dup = os.path.join(self.tmp, "dup")
        self.write_mask(dup, 0)
        self.write_mask(dup, 0, prefix="fat_mis_MASK0")
        # fat_mis_MASK0000 与 fat_mis_MASK00000 同号不同名。
        with self.assertRaises(BridgeError) as ctx:
            source_video.open_source({"path": dup})
        self.assertIn("重复", ctx.exception.message)
        loose = os.path.join(self.tmp, "loose")
        self.write_mask(loose, 0)
        self.write_mask(loose, 10)
        Image.new("RGB", (64, 64)).save(
            os.path.join(loose, "poster.png"))
        with self.assertRaises(BridgeError) as ctx:
            source_video.open_source({"path": loose})
        self.assertIn("没有帧号", ctx.exception.message)
        mixed = os.path.join(self.tmp, "mixed")
        self.write_mask(mixed, 0, size=64)
        self.write_mask(mixed, 10, size=32)
        with self.assertRaises(BridgeError) as ctx:
            source_video.open_source({"path": mixed})
        self.assertIn("尺寸不一致", ctx.exception.message)

    def test_apply_loader_sparse_writes_no_black_gap(self):
        import loader_nodes
        folder = os.path.join(self.tmp, "mask")
        for n in (0, 10, 20):
            self.write_mask(folder, n)
        out = os.path.join(self.tmp, "out")
        result = loader_nodes.do_loader_node({
            "node_id": "loader-1", "out_dir": out,
            "input_pattern": os.path.join(
                folder, "fat_mis_MASK%04d.png")})
        self.assertTrue(result["sparse"])
        self.assertEqual(result["present_frames"], [0, 10, 20])
        self.assertEqual(result["frame_count"], 21)
        self.assertEqual(sorted(os.listdir(out)), [
            ".mattebox-node-output", "frame_0000.png",
            "frame_0010.png", "frame_0020.png"])

    def test_load_pairs_sparse_gt_by_frame_number(self):
        src = os.path.join(self.tmp, "src")
        for i in range(21):
            write_pair(src, i, size=64)
        mask = os.path.join(self.tmp, "mask")
        # 每帧 alpha 灰度不同，取错帧立刻能看出来。
        for n, level in ((0, 60), (10, 120), (20, 240)):
            self.write_mask(mask, n, size=64, level=level)
        params = {
            "image_pattern": os.path.join(src, "image_%04d.png"),
            "ground_truth_pattern": os.path.join(
                mask, "fat_mis_MASK%04d.png"),
            "input_origins": {"image": 0, "ground_truth": 0},
        }
        from common import _expand_pattern
        pairs = copycat_nodes._load_pairs(
            params, _expand_pattern(params["image_pattern"]),
            _expand_pattern(params["ground_truth_pattern"]),
            [0, 10, 20])
        self.assertEqual(len(pairs), 3)
        centers = [float(pair[1][32, 32]) for pair in pairs]
        self.assertAlmostEqual(centers[0], 60 / 255, places=2)
        self.assertAlmostEqual(centers[1], 120 / 255, places=2)
        self.assertAlmostEqual(centers[2], 240 / 255, places=2)
        # 标了没有样本的帧：报清实际帧号，不拿黑图训练。
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes._load_pairs(
                params, _expand_pattern(params["image_pattern"]),
                _expand_pattern(params["ground_truth_pattern"]),
                [0, 5])
        self.assertIn("没有正确答案 alpha", ctx.exception.message)
        self.assertIn("0、10、20", ctx.exception.message)

    def test_cpp_auto_sample_marking_contract(self):
        # 界面契约：接 Ground Truth / 导入稀疏 alpha 后自动
        # 标记样本帧，手动标记只是可选增删。
        nodes = os.path.join(ROOT, "ui_runtime", "cpp", "ui",
                             "nodes")
        with open(os.path.join(
                nodes, "node_workspace_copycat.cpp"),
                encoding="utf-8") as fh:
            workspace = fh.read()
        self.assertIn("syncCopycatSamplesFromGroundTruth", workspace)
        self.assertIn("present_frames", workspace)
        self.assertIn("自动标记", workspace)
        with open(os.path.join(
                nodes, "node_param_panel_copycat.cpp"),
                encoding="utf-8") as fh:
            panel = fh.read()
        self.assertIn("自动标记", panel)
        with open(os.path.join(nodes, "node_types.h"),
                  encoding="utf-8") as fh:
            types = fh.read()
        self.assertIn('"sparse"', types)

    def test_gt_alpha_port_from_loader_maps_to_image(self):
        # 防呆契约（2026-12-19 Hashimoto 实测）：灰度 mask
        # 真 alpha 在 RGB、A 通道全 255，导入节点 Alpha 口
        # 接 Ground Truth 曾报全白。界面组装 copycatTrain
        # 参数时必须把导入节点 Alpha 口映射回 image 路
        # （去 channel='alpha'），两种接法结果一致；只对
        # 导入节点映射，真 alpha 节点不受影响。
        nodes = os.path.join(ROOT, "ui_runtime", "cpp", "ui",
                             "nodes")
        with open(os.path.join(nodes, "node_runner.cpp"),
                  encoding="utf-8") as fh:
            runner = fh.read()
        start = runner.index('"copycatTrain"')
        branch = runner[start:runner.index(
            '"copycatInference"', start)]
        self.assertIn('"loader"', branch)
        self.assertIn('"alpha"', branch)
        self.assertIn('remove(QStringLiteral("channel"))',
                      branch)
        self.assertIn('"ground_truth_pattern"', branch)
        self.assertIn('"image"', branch)

    def test_all_white_gt_error_tells_image_port(self):
        # 全白报错要说人话：提示改接导入节点『图像』口。
        src = os.path.join(self.tmp, "src")
        for i in range(3):
            write_pair(src, i, size=64)
        white = os.path.join(self.tmp, "white")
        os.makedirs(white, exist_ok=True)
        for i in range(3):
            Image.fromarray(
                np.full((64, 64), 255, dtype=np.uint8)).save(
                os.path.join(white, "alpha_%04d.png" % i))
        params = {
            "image_pattern": os.path.join(src, "image_%04d.png"),
            "ground_truth_pattern": os.path.join(
                white, "alpha_%04d.png"),
            "input_origins": {"image": 0, "ground_truth": 0},
        }
        from common import _expand_pattern
        with self.assertRaises(BridgeError) as ctx:
            copycat_nodes._load_pairs(
                params, _expand_pattern(params["image_pattern"]),
                _expand_pattern(params["ground_truth_pattern"]),
                [0, 1])
        self.assertIn("全白", ctx.exception.message)
        self.assertIn("改接『图像』口", ctx.exception.message)

    def test_training_time_text(self):
        # 状态栏训练时间：已用时 + 预计剩余（Hashimoto 要求）。
        self.assertEqual(
            copycat_nodes._format_duration(72), "1分12秒")
        self.assertEqual(
            copycat_nodes._format_duration(3723), "1时02分03秒")
        # 刚跑几步只显示已用时，不估剩余。
        self.assertEqual(
            copycat_nodes._training_time_text(5, 3, 9997),
            "已用 0分05秒")
        # 72 秒跑 833 步、剩 9167 步：预计约 13分12秒。
        self.assertEqual(
            copycat_nodes._training_time_text(72, 833, 9167),
            "已用 1分12秒 · 预计还需 13分12秒")

if __name__ == "__main__":
    unittest.main()
