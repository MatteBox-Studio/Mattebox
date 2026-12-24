# -*- coding: utf-8 -*-
"""模型目录测试：23 个模型都在，字段齐全，URL 不是空的，没写错的大小。

注意：id 用的是仓库里的真实 id（sam2.1_hiera_tiny，不是 sam2_tiny）；
mematte_vitb 只有 Google Drive 手动下载，没有 URL，是设计如此，不是缺失。
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
from models_catalog import MODELS, by_id, by_module, recommended_id


class TestCatalog(unittest.TestCase):
    def test_count(self):
        self.assertEqual(len(MODELS), 40)  # 2026-12-22 +PixelMatte HiDream-8B FP8

    def test_fields(self):
        for m in MODELS:
            for f in ("id", "module", "name", "file", "remark", "license"):
                self.assertTrue(m.get(f), f"{m.get('id')} 缺字段 {f}")
            # 手动下载的没有 url 是设计如此，不是缺失：
            # mematte_vitb 只有 Google Drive；videomama 是文件夹下载；
            # 目录型权重（dir=True）是整目录拷贝，应用内没有单文件直链。
            # birefnet 单文件版已找到官方 GitHub release 直链，不再手动。
            if m["id"] not in ("mematte_vitb", "videomama", "corridorkey_v2", "matanyone_e", "sam2matting_tiny", "sam2matting_base_plus", "sam2matting_sam3", "mam2_approx", "auto_rvm", "bmv2_mobilenetv2", "bmv2_resnet50", "lama", "inspyrenet") and not m.get("dir"):  # 2026-12-18 新接模型权重为本地整包，无单文件直链
                self.assertTrue(m.get("url"), f"{m['id']} 缺下载地址")
                self.assertTrue(m["url"].startswith("http"),
                                f"{m['id']} 的下载地址不是 http(s)：{m['url']}")

    def test_size_corrections(self):
        # SAM2 tiny：约 156MB（38.9M 参数），不是约 40MB
        self.assertEqual(by_id("sam2.1_hiera_tiny")["size_mb"], 156)
        self.assertEqual(by_id("sam2.1_hiera_small")["size_mb"], 184)
        self.assertEqual(by_id("sam2.1_hiera_base_plus")["size_mb"], 324)
        self.assertEqual(by_id("sam2.1_hiera_large")["size_mb"], 898)
        # C-S1：第 27 轮更正——rvm_mobilenetv3 14→16（实测 15.5MB），
        # rvm_resnet50 100→108（实测 108.1MB），mematte_vits 111→117（实测 116.9MB）。
        self.assertEqual(by_id("rvm_mobilenetv3")["size_mb"], 16)
        self.assertEqual(by_id("rvm_resnet50")["size_mb"], 108)
        self.assertEqual(by_id("mematte_vits")["size_mb"], 117)
        self.assertEqual(by_id("matanyone2")["size_mb"], 141)

    def test_licenses(self):
        self.assertEqual(by_id("matanyone2")["license"], "NTU S-Lab 1.0（非商业）")
        self.assertEqual(by_id("sam2.1_hiera_base_plus")["license"], "Apache-2.0")
        self.assertEqual(by_id("rvm_mobilenetv3")["license"], "GPL-3.0")
        self.assertEqual(by_id("vitmatte_base")["license"], "MIT（模型卡 Apache-2.0）")

    def test_recommended(self):
        self.assertEqual(recommended_id("sam2"), "sam2.1_hiera_base_plus")
        self.assertEqual(recommended_id("matanyone2"), "matanyone2")
        self.assertEqual(recommended_id("vitmatte"), "vitmatte_base_hf")
        self.assertEqual(recommended_id("rvm"), "rvm_mobilenetv3")
        self.assertEqual(recommended_id("corridorkey"), "corridorkey_green")

    def test_by_module(self):
        self.assertEqual(len(by_module("sam2")), 7)
        self.assertEqual(len(by_module("matanyone2")), 8)
        self.assertEqual(len(by_module("vitmatte")), 11)  # 2026-12-22 +HiDream
        self.assertEqual(len(by_module("rvm")), 2)
        self.assertEqual(len(by_module("corridorkey")), 3)

    def test_gated_models_have_flag(self):
        self.assertTrue(by_id("sam3")["gated"])
        self.assertTrue(by_id("sam3.1")["gated"])
        self.assertFalse(by_id("sam2.1_hiera_base_plus")["gated"])

    def test_mirror_url_pattern(self):
        # 国内镜像两种：HF 模型走 hf-mirror.com；GitHub release 模型
        # （MatAnyone2/RVM）走 gh-proxy/ghfast 加速前缀。
        for m in MODELS:
            if m.get("mirror_url"):
                self.assertTrue(
                    "hf-mirror.com" in m["mirror_url"]
                    or "gh-proxy.com" in m["mirror_url"]
                    or "ghfast.top" in m["mirror_url"],
                    f"{m['id']} 的国内镜像不是已知镜像：{m['mirror_url']}")

    def test_unknown_id_returns_none(self):
        self.assertIsNone(by_id("not_a_model"))

    def test_matanyone2_url_is_github_release(self):
        # MatAnyone2 的 .pth 在 GitHub release v1.0.0，约 141MB；
        # HF 官方仓库只有 model.safetensors（格式不同），不能当 .pth 下。
        m = by_id("matanyone2")
        self.assertEqual(
            m["url"],
            "https://github.com/pq-yang/MatAnyone2/releases/download/v1.0.0/matanyone2.pth")

    def test_urls_point_at_files_not_repo_pages(self):
        # 回归测试：BiRefNet / VideoMaMa 曾经把仓库主页当下载地址，
        # 下到的是 HTML。所有 url 必须指向具体文件（resolve / releases
        # download / 带文件后缀），不能是光秃秃的仓库页。
        for m in MODELS:
            url = m.get("url")
            if not url:
                continue
            self.assertTrue(
                "/resolve/" in url or "/releases/download/" in url
                or url.rsplit("/", 1)[-1].count(".") >= 1,
                f"{m['id']} 的 url 像仓库主页而不是文件：{url}")

    def test_no_duplicate_catalog_file(self):
        # models_catalog.py 是模型目录的唯一事实来源；config/models.json
        # 是重复副本，已删除（且它被 .gitignore 的 /config/ 忽略，
        # 新克隆根本拿不到，留着只会和目录漂移）。
        import os
        root = os.path.join(os.path.dirname(__file__), "..")
        self.assertFalse(
            os.path.exists(os.path.join(root, "config", "models.json")),
            "config/models.json 是重复副本，不应存在")
