# -*- coding: utf-8 -*-
"""工程加载时旧 outputs 失效契约测试（2026-12-19）。

用户报：选中样本推理节点，看到乱七八糟的结果，不像验收报告。
根因：真实样本工程由上午 GUI 测试工程改 params 拼出，节点
outputs/state 还留着上午色键短训的结果（loader 缓存 960×540、
推理 alpha 是旧模型算的），state=Done 让单帧预览直接显示旧图、
永不重算。outputs 里其实记了出处（loader source.path、推理
copycat.model_file、训练 copycat.data_dir），加载时没人对。

钉住修复：GraphModel::fromJson 加载后必须校验这三类出处与
当前 params 是否一致，对不上清 outputs 标脏并传播下游，
选中节点时单帧预览才会按新参数自动重算。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class TestStaleOutputsInvalidatedOnLoad(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.graph = read("ui_runtime", "cpp", "ui", "nodes",
                         "graph_model.cpp")
        start = cls.graph.index("bool GraphModel::fromJson")
        cls.body = cls.graph[start:]

    def test_loader_source_path_checked_against_param(self):
        self.assertIn('QStringLiteral("loader")', self.body)
        self.assertIn('QStringLiteral("source")', self.body)
        self.assertIn('QStringLiteral("path")', self.body)

    def test_copycat_inference_model_file_checked(self):
        self.assertIn('QStringLiteral("copycatInference")', self.body)
        self.assertIn('QStringLiteral("model_file")', self.body)

    def test_copycat_train_data_dir_checked(self):
        self.assertIn('QStringLiteral("copycatTrain")', self.body)
        self.assertIn('QStringLiteral("data_dir")', self.body)

    def test_mismatch_clears_outputs_and_marks_dirty(self):
        self.assertIn("instance.outputs = {};", self.body)
        self.assertIn("instance.state = NodeState::Dirty;", self.body)

    def test_stale_propagates_downstream(self):
        # 上游作废，下游 Done 结果不能再当现行结果显示。
        self.assertIn("stale.contains(conn.fromNode)", self.body)
        self.assertIn("stale.insert(conn.toNode)", self.body)

    def test_validation_runs_before_nodes_assigned(self):
        self.assertLess(self.body.index("QSet<QString> stale;"),
                        self.body.index("m_nodes = nodes;"))


if __name__ == "__main__":
    unittest.main()
