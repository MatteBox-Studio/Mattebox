# -*- coding: utf-8 -*-
"""MatteBox 模型目录：所有支持的模型，下拉菜单的数据来源。

每条记录的字段：
  id          模型在 MatteBox 里的稳定编号（界面下拉和桥方法都用它）
  module      所属模块，也是 models/<module>/ 子文件夹名
  name        界面下拉里显示的名字
  file        权重文件名（下载后放在 models/<module>/ 里）
  dir         True 表示 file 是目录名（Hugging Face transformers 权重目录，
              比如 ViTMatte-B/ 里有 config.json + pytorch_model.bin），
              只能整目录拷到 models/<module>/，应用内没有单文件直链
  size_mb     权重大小（十进制 MB，即字节数 / 1,000,000，不是 MiB：
              实测 tiny 156,008,466 字节 ≈ 156 MB）。下载器按
              1000*1000 算预期字节数，别改成 1024*1024，否则下完
              的模型会被当成“大小不对”删掉（R23）。None 表示以仓库
              页面为准，不瞎编数字
  remark      一行备注：大小 + 速度/画质，界面直接显示
  license     权重协议
  url         国外直链（官方源，优先试）。None 表示没有稳定直链，需手动下载
  mirror_url  国内镜像（第一兜底）。None 表示没有已知国内镜像
  extra_mirror_urls  更多国内镜像（按顺序再兜底），没有就空列表
  manual_url  手动下载页（国外）；manual_mirror_url 国内手动页/说明页
  source_note 源说明：国外源/国内源分别是什么、为什么没有国内源
  sha256      校验值。None 表示未核对，下载后跳过校验并在日志里写明
  gated       True 表示要先在 Hugging Face 申请权限/登录才能下载
  recommended True 表示该模块默认推荐的那个

大小核对（2026-12-10 查资料核对过）：
  SAM2.1 各档按 HF 文件页实测（2026-12-10 三轮核对）：tiny 156MB，
  small 184MB，base_plus 324MB，large 898MB。
  注意：规格书初稿写 tiny“约 40MB”是错的，那是参数量不是文件大小，
  这里已按下载大小更正。
  MatAnyone2 matanyone2.pth 约 141MB（GitHub release v1.0.0，Videomatte-HQ
  INSTALL 也写 ~135MB；HF 上的 model.safetensors 同样 141MB、35.3M 参数。
  之前写 400MB 是错的，已更正。MatAnyone v1 matanyone.pth 141MB。
  ViTMatte .pth 按 lcolok/ViTMatte 文件页：S_DIS 103MB，B_DIS 387MB。
  EfficientTAM s_512x512 136.4MB（sha256 已核对，见下）。
  VideoMaMa 还要另下 SVD 基础模型（约 20GB），VideoMaMa UNet 约 3GB，
  合计约 23GB，下载要预留 25GB 磁盘。
  MEMatte mam2_matter.pth 116,874,309 字节 ≈ 117MB（Chenyi007/Matting-Anything-2）。
  RVM mobilenetv3_fp32.torchscript 实测 15.5MB → 16MB，rvm_resnet50_fp32.torchscript
  实测 108.1MB → 108MB（第 27 轮按十进制 MB 更正，之前写 14/100 是错的）。
  SAM3 sam3.pt 3.45GB，SAM3.1 sam3.1_multiplex.pt（facebook/sam3.1）。
  CorridorKey 绿/蓝 safetensors 均实测 398,849,256 字节 ≈ 398.85MB
  （2026-12-12 HF API blobs 核对，sha256 见下；官方 README 的 ~300MB 不准）。
"""
from __future__ import annotations

# 国内镜像前缀：HF Mirror 是 Hugging Face 的国内镜像站，
# 把 huggingface.co 换成 hf-mirror.com 其余路径不变。
HF_MIRROR_PREFIX = "https://hf-mirror.com"

# GitHub release 的国内加速前缀（2026-12 核对：gh-proxy.com / ghfast.top
# 用法都是把完整 GitHub 链接拼在前缀后面，release 附件可下）。
# 它们是第三方公益代理，只作国外直链失败后的兜底；下完有大小校验，
# 有 sha256 的模型还会验 sha256，代理搬错文件会被拦下。
# 前缀：https://gh-proxy.com/ 与 https://ghfast.top/（URL 里写全，
# 界面/日志里一眼能看出走的是哪个源）。

MODELS = [
    # ---- 粗选：SAM2 ----
    {
        "id": "sam2.1_hiera_tiny", "module": "sam2",
        "rel_path": "SAM2.1/sam2.1_hiera_tiny.pt",
        "family": "sam2.1",
        "name": "sam2.1_hiera_tiny",
        "file": "sam2.1_hiera_tiny.pt", "size_mb": 156,
        "remark": "约156MB，超轻，速度最快，画质最差，只适合快速试",
        "license": "Apache-2.0",
        "url": "https://dl.fbaipublicfiles.com/segment_anything_2/092824/sam2.1_hiera_tiny.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam2.1-hiera-tiny/resolve/main/sam2.1_hiera_tiny.pt",
        "extra_mirror_urls": ["https://hf-mirror.com/camenduru/sam2-1-hiera/resolve/main/sam2.1_hiera_tiny.pt"],
        "source_note": "国外官方源 Meta 的 dl.fbaipublicfiles 直链；国内兜底 hf-mirror 镜像 Meta 官方 HF 仓库 facebook/sam2.1-hiera-tiny 里的同名 .pt，再兜底 camenduru/sam2-1-hiera（四档 .pt 都在）。", "sha256": None, "gated": False,
        "recommended": False,
    },
    {
        "id": "sam2.1_hiera_small", "module": "sam2",
        "rel_path": "SAM2.1/sam2.1_hiera_small.pt",
        "family": "sam2.1",
        "name": "sam2.1_hiera_small",
        "file": "sam2.1_hiera_small.pt", "size_mb": 184,
        "remark": "约184MB，轻，速度快，日常够用",
        "license": "Apache-2.0",
        "url": "https://dl.fbaipublicfiles.com/segment_anything_2/092824/sam2.1_hiera_small.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam2.1-hiera-small/resolve/main/sam2.1_hiera_small.pt",
        "extra_mirror_urls": ["https://hf-mirror.com/camenduru/sam2-1-hiera/resolve/main/sam2.1_hiera_small.pt"],
        "source_note": "国外官方源 Meta 的 dl.fbaipublicfiles 直链；国内兜底 hf-mirror 镜像 Meta 官方 HF 仓库 facebook/sam2.1-hiera-small 里的同名 .pt，再兜底 camenduru/sam2-1-hiera（四档 .pt 都在）。", "sha256": None, "gated": False,
        "recommended": False,
    },
    {
        "id": "sam2.1_hiera_base_plus", "module": "sam2",
        "rel_path": "SAM2.1/sam2.1_hiera_base_plus.pt",
        "family": "sam2.1",
        "name": "sam2.1_hiera_base_plus",
        "file": "sam2.1_hiera_base_plus.pt", "size_mb": 324,
        "remark": "约324MB，平衡，画质和速度都好，5060 Ti 推荐",
        "license": "Apache-2.0",
        "url": "https://dl.fbaipublicfiles.com/segment_anything_2/092824/sam2.1_hiera_base_plus.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam2.1-hiera-base-plus/resolve/main/sam2.1_hiera_base_plus.pt",
        "extra_mirror_urls": ["https://hf-mirror.com/camenduru/sam2-1-hiera/resolve/main/sam2.1_hiera_base_plus.pt"],
        "source_note": "国外官方源 Meta 的 dl.fbaipublicfiles 直链；国内兜底 hf-mirror 镜像 Meta 官方 HF 仓库 facebook/sam2.1-hiera-base-plus 里的同名 .pt，再兜底 camenduru/sam2-1-hiera（四档 .pt 都在）。", "sha256": None, "gated": False,
        "recommended": True,
    },
    {
        "id": "sam2.1_hiera_large", "module": "sam2",
        "rel_path": "SAM2.1/sam2.1_hiera_large.pt",
        "family": "sam2.1",
        "name": "sam2.1_hiera_large",
        "file": "sam2.1_hiera_large.pt", "size_mb": 898,
        "remark": "约898MB，最重，画质最好，慢很多",
        "license": "Apache-2.0",
        "url": "https://dl.fbaipublicfiles.com/segment_anything_2/092824/sam2.1_hiera_large.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam2.1-hiera-large/resolve/main/sam2.1_hiera_large.pt",
        "extra_mirror_urls": ["https://hf-mirror.com/camenduru/sam2-1-hiera/resolve/main/sam2.1_hiera_large.pt"],
        "source_note": "国外官方源 Meta 的 dl.fbaipublicfiles 直链；国内兜底 hf-mirror 镜像 Meta 官方 HF 仓库 facebook/sam2.1-hiera-large 里的同名 .pt，再兜底 camenduru/sam2-1-hiera（四档 .pt 都在）。", "sha256": None, "gated": False,
        "recommended": False,
    },
    {
        "id": "efficienttam_s_512", "module": "sam2",
        "rel_path": "EfficientTAM/efficienttam_s_512x512.pt",
        "family": "efficienttam",
        "name": "EfficientTAM_s_512",
        "file": "efficienttam_s_512x512.pt", "size_mb": 136,
        "remark": "约136MB，轻量跟踪备选，速度快，边缘差一点",
        "license": "Apache-2.0",
        "url": "https://huggingface.co/yunyangx/efficient-track-anything/resolve/main/efficienttam_s_512x512.pt",
        "mirror_url": "https://hf-mirror.com/yunyangx/efficient-track-anything/resolve/main/efficienttam_s_512x512.pt",
        "source_note": "国外官方源 HF yunyangx/efficient-track-anything；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": "67b5840012737ed2c94a4cb8787c5c1b27b3a946045d2e602e65ef77230b6085",
        "gated": False, "recommended": False,
    },
    {
        "id": "sam3", "module": "sam2",
        "rel_path": "SAM3.1/sam3.pt",
        "family": "sam3",
        "name": "SAM3（facebook/sam3）",
        "file": "sam3.pt", "size_mb": 3450,
        "remark": "约3.45GB，文字/概念提示分割，须先在 HF 申请权限并登录",
        "license": "SAM License（Meta）",
        "url": "https://huggingface.co/facebook/sam3/resolve/main/sam3.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam3/resolve/main/sam3.pt",
        "source_note": "国外官方源 HF facebook/sam3（门控，须申请权限）；国内兜底 hf-mirror 同仓库，但门控同样生效，应用内下不了，只能手动。",
        "sha256": None, "gated": True, "recommended": False,
    },
    {
        "id": "sam3.1", "module": "sam2",
        "rel_path": "SAM3.1/sam3.1_multiplex.pt",
        "family": "sam3",
        "name": "SAM3.1（facebook/sam3.1）",
        "file": "sam3.1_multiplex.pt", "size_mb": 3503,
        "remark": "多目标复用，单卡一次跟多个目标，须先在 HF 申请权限并登录",
        "license": "SAM License（Meta）",
        "url": "https://huggingface.co/facebook/sam3.1/resolve/main/sam3.1_multiplex.pt",
        "mirror_url": "https://hf-mirror.com/facebook/sam3.1/resolve/main/sam3.1_multiplex.pt",
        "source_note": "国外官方源 HF facebook/sam3.1（门控，须申请权限）；国内兜底 hf-mirror 同仓库，但门控同样生效，应用内下不了，只能手动。",
        "sha256": None, "gated": True, "recommended": False,
    },
    # ---- 抠像：MatAnyone / VideoMaMa / RVM ----
    {
        "id": "matanyone", "module": "matanyone2",
        "rel_path": "MatAnyone/matanyone.pth",
        "family": "matanyone",
        "name": "MatAnyone 1",
        "file": "matanyone.pth", "size_mb": 141,
        "remark": "141MB，老版，速度快一点，复杂背景容易认错",
        "license": "NTU S-Lab 1.0（非商业）",
        "url": "https://huggingface.co/not-lain/matanyone-files/resolve/main/matanyone.pth",
        "mirror_url": "https://hf-mirror.com/not-lain/matanyone-files/resolve/main/matanyone.pth",
        "source_note": "国外源 HF not-lain/matanyone-files 的 matanyone.pth；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "matanyone2", "module": "matanyone2",
        "rel_path": "MatAnyone/matanyone2.pth",
        "family": "matanyone",
        "name": "MatAnyone 2",
        "file": "matanyone2.pth", "size_mb": 141,
        "remark": "约141MB，新版，头发和复杂背景稳很多，5060 Ti 推荐",
        "license": "NTU S-Lab 1.0（非商业）",
        "url": "https://github.com/pq-yang/MatAnyone2/releases/download/v1.0.0/matanyone2.pth",
        "mirror_url": "https://gh-proxy.com/https://github.com/pq-yang/MatAnyone2/releases/download/v1.0.0/matanyone2.pth",
        "extra_mirror_urls": ["https://ghfast.top/https://github.com/pq-yang/MatAnyone2/releases/download/v1.0.0/matanyone2.pth"],
        "source_note": "国外官方源 GitHub release v1.0.0 的 matanyone2.pth；HF 官方仓库 PeiqingYang/MatAnyone2 只有 model.safetensors（格式不同，不能当 .pth），所以国内兜底走 GitHub 加速代理 gh-proxy.com，再兜底 ghfast.top。",
        "sha256": None, "gated": False, "recommended": True,
    },
    {
        "id": "corridorkey_green", "module": "corridorkey",
        "rel_path": "corridorkey/CorridorKey_v1.0.safetensors",
        "family": "corridorkey",
        "name": "CorridorKey 绿幕",
        "file": "CorridorKey_v1.0.safetensors", "size_mb": 398.85,
        "remark": "约399MB，绿幕专用，出前景+Alpha，非商用",
        "license": "CORRIDOR KEY LICENCE 1.0（CC BY-NC-SA 4.0+附加，非商业）",
        "url": "https://huggingface.co/nikopueringer/CorridorKey_v1.0/resolve/main/CorridorKey_v1.0.safetensors",
        "mirror_url": "https://hf-mirror.com/nikopueringer/CorridorKey_v1.0/resolve/main/CorridorKey_v1.0.safetensors",
        "source_note": "国外官方源 HF nikopueringer/CorridorKey_v1.0 的 CorridorKey_v1.0.safetensors（实测 398,849,256 字节）；国内兜底 hf-mirror 同仓库同文件。权重由用户自己下载，不随安装包分发。",
        "sha256": "74d614f7d92fc559a118c30a7deadedc3cacd8ef83dcb85a030d0bed7af8b20b",
        "gated": False, "recommended": True,
    },
    {
        "id": "corridorkey_blue", "module": "corridorkey",
        "rel_path": "corridorkey/CorridorKeyBlue_1.0.safetensors",
        "family": "corridorkey",
        "name": "CorridorKey 蓝幕",
        "file": "CorridorKeyBlue_1.0.safetensors", "size_mb": 398.85,
        "remark": "约399MB，蓝幕专用，出前景+Alpha，非商用",
        "license": "CORRIDOR KEY LICENCE 1.0（CC BY-NC-SA 4.0+附加，非商业）",
        "url": "https://huggingface.co/nikopueringer/CorridorKeyBlue_1.0/resolve/main/CorridorKeyBlue_1.0.safetensors",
        "mirror_url": "https://hf-mirror.com/nikopueringer/CorridorKeyBlue_1.0/resolve/main/CorridorKeyBlue_1.0.safetensors",
        "source_note": "国外官方源 HF nikopueringer/CorridorKeyBlue_1.0 的 CorridorKeyBlue_1.0.safetensors（实测 398,849,256 字节）；国内兜底 hf-mirror 同仓库同文件。权重由用户自己下载，不随安装包分发。",
        "sha256": "43bc5f6a08a9e5effe5d633d0d84bb0aff91037b35ab85d16cd812b38c5cac23",
        "gated": False, "recommended": False,
    },
    {
        "id": "videomama", "module": "matanyone2",
        "rel_path": "MatAnyone/videomama_unet",
        "family": "videomama",
        "name": "VideoMaMa（SammyLim/VideoMaMa）",
        "file": "videomama_unet", "size_mb": None,
        "remark": "扩散模型，文件夹下载，另需 SVD 基础模型约 20GB，"
                  "UNet 约 3GB，合计约 23GB，下载时预留 25GB 磁盘，"
                  "显存要求很高，5060 Ti 未验证，备选",
        "license": "Stability AI Community License",
        # 不是单个文件：VideoMaMa UNet 是一个 HF 仓库文件夹，另需
        # SVD 基础模型（stabilityai/stable-video-diffusion-img2vid-xt，
        # 要先在 HF 接受协议）。单文件下载器下不了整包，不给 url 假装能下；
        # 手动页国外/国内都给，国内走 hf-mirror 同仓库。
        "url": None, "mirror_url": None,
        "manual_url": "https://huggingface.co/SammyLim/VideoMaMa",
        "manual_mirror_url": "https://hf-mirror.com/SammyLim/VideoMaMa",
        "source_note": "无单文件直链：UNet 是 HF 仓库 SammyLim/VideoMaMa 整个文件夹，另需 SVD 基础模型 stabilityai/stable-video-diffusion-img2vid-xt（须接受协议）；手动下时国外用 huggingface.co、国内把域名换 hf-mirror.com 下同仓库。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "rvm_mobilenetv3", "module": "rvm",
        "rel_path": "RVM/rvm_mobilenetv3.pth",
        "family": "rvm",
        "name": "RVM mobilenetv3",
        "file": "rvm_mobilenetv3_fp32.torchscript", "size_mb": 16,
        "remark": "16MB，超轻，速度最快，画质差一点",
        "license": "GPL-3.0",
        "url": "https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_mobilenetv3_fp32.torchscript",
        "mirror_url": "https://gh-proxy.com/https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_mobilenetv3_fp32.torchscript",
        "extra_mirror_urls": ["https://ghfast.top/https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_mobilenetv3_fp32.torchscript"],
        "source_note": "国外官方源 GitHub release v1.0.0；国内兜底 GitHub 加速代理 gh-proxy.com / ghfast.top。官方另有百度网盘（提取码 gym7）可手动下，见 manual_url。",
        "manual_url": "https://pan.baidu.com/s/1puPSxQqgBFOVpW4W7AolkA",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "rvm_resnet50", "module": "rvm",
        "rel_path": "RVM/rvm_resnet50_fp32.torchscript",
        "family": "rvm",
        "name": "RVM resnet50",
        "file": "rvm_resnet50_fp32.torchscript", "size_mb": 108,
        "remark": "约108MB，比 mobilenet 画质好，备选",
        "license": "GPL-3.0",
        "url": "https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_resnet50_fp32.torchscript",
        "mirror_url": "https://gh-proxy.com/https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_resnet50_fp32.torchscript",
        "extra_mirror_urls": ["https://ghfast.top/https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_resnet50_fp32.torchscript"],
        "source_note": "国外官方源 GitHub release v1.0.0；国内兜底 GitHub 加速代理 gh-proxy.com / ghfast.top。官方另有百度网盘（提取码 gym7）可手动下，见 manual_url。",
        "manual_url": "https://pan.baidu.com/s/1puPSxQqgBFOVpW4W7AolkA",
        "sha256": None, "gated": False, "recommended": False,
    },
    # ---- 精修：ViTMatte-B + PixelMatte PRX-7B FP8 + HiDream-8B FP8；
    # PRX bf16/int8 档 2026-12-22 移除，工程内 bf16 权重删除（F: 备份保留）。
    # BiRefNet 系单图模型归「参考单帧抠图」节点（auto_* 条目），
    # 旧 vitmatte 模块条目 nodes=__archived__ 不再出现在任何下拉。
    # MEMatte ViT-S 归粗选跟踪。
    {
        "id": "vitmatte_small", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "ViTMatte-B/ViTMatte_S_DIS.pth",
        "family": "vitmatte",
        "name": "vitmatte-small-composition-1k",
        "file": "ViTMatte_S_DIS.pth", "size_mb": 103,
        "remark": "103MB，小版，快，修一般边缘够用",
        "license": "MIT（模型卡 Apache-2.0）",
        "url": "https://huggingface.co/lcolok/ViTMatte/resolve/main/ViTMatte_S_DIS.pth",
        "mirror_url": "https://hf-mirror.com/lcolok/ViTMatte/resolve/main/ViTMatte_S_DIS.pth",
        "source_note": "国外源 HF lcolok/ViTMatte；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "vitmatte_base", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "ViTMatte-B/ViTMatte_B_DIS.pth",
        "family": "vitmatte",
        "name": "vitmatte-base-composition-1k",
        "file": "ViTMatte_B_DIS.pth", "size_mb": 387,
        "remark": "387MB，大版，慢一点，头发丝更细，推荐",
        "license": "MIT（模型卡 Apache-2.0）",
        "url": "https://huggingface.co/lcolok/ViTMatte/resolve/main/ViTMatte_B_DIS.pth",
        "mirror_url": "https://hf-mirror.com/lcolok/ViTMatte/resolve/main/ViTMatte_B_DIS.pth",
        "source_note": "国外源 HF lcolok/ViTMatte；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "mematte_vits", "module": "vitmatte", "nodes": ["select"],
        "rel_path": "mam2/mam2_matter.pth",
        "family": "mematte",
        "name": "MEMatte ViT-S",
        "file": "mam2_matter.pth", "size_mb": 117,
        "remark": "约117MB，粗选跟踪后逐帧软化成软 alpha（SAM2.1 大模型跟踪 + MEMatte）",
        "license": "见 Matting Anything 2 仓库",
        "url": "https://huggingface.co/Chenyi007/Matting-Anything-2/resolve/main/mam2_matter.pth",
        "mirror_url": "https://hf-mirror.com/Chenyi007/Matting-Anything-2/resolve/main/mam2_matter.pth",
        "source_note": "国外源 HF Chenyi007/Matting-Anything-2 的 mam2_matter.pth；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "mematte_vitb", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "mam2/MEMatte_ViTB_DIM.pth",
        "family": "mematte",
        "name": "MEMatte ViT-B",
        "file": "MEMatte_ViTB_DIM.pth", "size_mb": None,
        "remark": "B 版细，高分辨率备选，官方只在 Google Drive 提供，需手动放",
        "license": "见 Matting Anything 2 仓库",
        "url": None, "mirror_url": None, "sha256": None,
        "manual_url": "https://github.com/linyiheng123/MEMatte",
        "manual_mirror_url": None,
        "source_note": "无国内源、也无国外直链：官方 MEMatte_ViTB_DIM.pth 只在 Google Drive 提供（链接在官方仓库 linyiheng123/MEMatte 的 README 里），HF 上没有同名文件；只能手动下后放到 models/vitmatte/。",
        "gated": False, "recommended": False,
    },
    {
        "id": "birefnet", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "BiRefNet/BiRefNet-general-epoch_244.pth",
        "family": "birefnet",
        "name": "BiRefNet（图片抠像备选）",
        # 885 = 十进制 MB（GitHub 页面显示 844 MiB，HF 指针文件
        # 写 885 MB、sha256 见下，2026-12 核对）。
        "file": "BiRefNet-general-epoch_244.pth", "size_mb": 885,
        "remark": "约885MB，图片抠像备选，2048 高清，MIT 协议",
        "license": "MIT",
        # 国外官方源是 GitHub release v1 的 .pth 直链（不是仓库主页）；
        # 国内兜底 hf-mirror 镜像 yiwangsimple/BiRefNet-general-epoch_244
        # 里的同名文件，下完验 sha256，镜像搬错会被拦下。
        "url": "https://github.com/ZhengPeng7/BiRefNet/releases/download/v1/BiRefNet-general-epoch_244.pth",
        "mirror_url": "https://hf-mirror.com/yiwangsimple/BiRefNet-general-epoch_244/resolve/main/BiRefNet-general-epoch_244.pth",
        "extra_mirror_urls": ["https://gh-proxy.com/https://github.com/ZhengPeng7/BiRefNet/releases/download/v1/BiRefNet-general-epoch_244.pth"],
        "source_note": "国外官方源 GitHub release v1 直链；国内兜底 hf-mirror 同名文件（验 sha256），再兜底 gh-proxy.com 加速官方直链。",
        "sha256": "11341a6a1c12646627e8d28da025bfec8aad027929d377cbe8fd4759636cc77c",
        "gated": False, "recommended": False,
    },
    # ---- 精修：Hugging Face 目录型权重（整目录拷贝，应用内无单文件直链）----
    # 本机归档 F:\MatteBox\archive\models\ 已备好这四份，复制到
    # models/vitmatte/ 即可离线用；目录里不要带 handler.py 之类无关文件。
    {
        "id": "vitmatte_base_hf", "module": "vitmatte", "nodes": ["refine", "rotoBrush"],
        "rel_path": "ViTMatte-B",
        "family": "vitmatte",
        "name": "ViTMatte-B（Hugging Face 目录版）",
        "file": "ViTMatte-B", "dir": True, "size_mb": 387,
        "remark": "约387MB，ViTMatte 大版目录权重（config.json + pytorch_model.bin），"
                  "头发丝细，离线直接加载",
        "license": "MIT（模型卡 Apache-2.0）",
        "url": None, "mirror_url": None,
        "manual_url": "https://huggingface.co/hustvl/vitmatte-base-composition-1k",
        "manual_mirror_url": "https://hf-mirror.com/hustvl/vitmatte-base-composition-1k",
        "source_note": "Hugging Face hustvl/vitmatte-base-composition-1k 的 transformers 目录格式；"
                       "本机归档 F:\\MatteBox\\archive\\models\\ViTMatte-B 已有整份，把 ViTMatte-B 目录"
                       "（config.json、preprocessor_config.json、pytorch_model.bin）拷到 "
                       "models/vitmatte/ 即可；没有单文件直链，应用内下不了。",
        "sha256": None, "gated": False, "recommended": True,
    },
    {
        "id": "birefnet_hf", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "BiRefNet",
        "family": "birefnet",
        "name": "BiRefNet 通用分割（目录版）",
        "file": "BiRefNet", "dir": True, "size_mb": 444.47,
        "remark": "约444MB，BiRefNet 通用显著目标分割（整图重抠 + 粗蒙版约束），"
                  "1024 输入，MIT 协议",
        "license": "MIT",
        "url": None, "mirror_url": None,
        "manual_url": "https://huggingface.co/ZhengPeng7/BiRefNet",
        "manual_mirror_url": "https://hf-mirror.com/ZhengPeng7/BiRefNet",
        "source_note": "Hugging Face ZhengPeng7/BiRefNet 的 transformers 自定义代码目录；"
                       "本机归档 F:\\MatteBox\\archive\\models\\BiRefNet 已有整份，把 BiRefNet 目录"
                       "（config.json、BiRefNet_config.py、birefnet.py、model.safetensors）"
                       "拷到 models/vitmatte/ 即可；没有单文件直链，应用内下不了。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "birefnet_hr_matting", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "BiRefNet_HR-matting",
        "family": "birefnet",
        "name": "BiRefNet HR-Matting（目录版）",
        "file": "BiRefNet_HR-matting", "dir": True, "size_mb": 444.47,
        "remark": "约444MB，BiRefNet-HR 发丝级抠图（2048 输入，整图重抠 + 粗蒙版约束），"
                  "MIT 协议",
        "license": "MIT",
        "url": None, "mirror_url": None,
        "manual_url": "https://huggingface.co/ZhengPeng7/BiRefNet_HR-matting",
        "manual_mirror_url": "https://hf-mirror.com/ZhengPeng7/BiRefNet_HR-matting",
        "source_note": "Hugging Face ZhengPeng7/BiRefNet_HR-matting 的 transformers 自定义代码目录；"
                       "本机归档 F:\\MatteBox\\archive\\models\\BiRefNet_HR-matting 已有整份，把 "
                       "BiRefNet_HR-matting 目录（config.json、BiRefNet_config.py、birefnet.py、"
                       "model.safetensors）拷到 models/vitmatte/ 即可；没有单文件直链，应用内下不了。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "lucida", "module": "vitmatte", "nodes": ["__archived__"],
        "rel_path": "Lucida",
        "family": "birefnet",
        "name": "Lucida（目录版）",
        "file": "Lucida", "dir": True, "size_mb": 884.88,
        "remark": "约885MB，在 BiRefNet_HR 上微调的发丝抠图模型（2048 输入，"
                  "整图重抠 + 粗蒙版约束），MIT 协议",
        "license": "MIT",
        "url": None, "mirror_url": None,
        "manual_url": "https://huggingface.co/egeorcun/lucida",
        "manual_mirror_url": "https://hf-mirror.com/egeorcun/lucida",
        "source_note": "Hugging Face egeorcun/lucida 的 transformers 自定义代码目录（基于 "
                       "BiRefNet_HR 微调）；本机归档 F:\\MatteBox\\archive\\models\\Lucida 已有整份，把 "
                       "Lucida 目录（config.json、BiRefNet_config.py、birefnet.py、model.safetensors）"
                       "拷到 models/vitmatte/ 即可；没有单文件直链，应用内下不了。",
        "sha256": None, "gated": False, "recommended": False,
    },
    # ---- 2026-12-18 模型接入：一个模型一个文件夹（rel_path 指向并列目录）----
    {"id": "corridorkey_v2", "module": "corridorkey", "family": "corridorkey2",
     "rel_path": "CorridorKey2.0/corridorkey_v2.safetensors",
     "name": "CorridorKey 2.0（绿/蓝幕，hint可选）", "file": "corridorkey_v2.safetensors", "size_mb": 2661.70,
     "remark": "约2.66GB+基础模型，绿/蓝幕原生分辨率抠像出前景+Alpha，不连粗蒙版也能跑，非商用",
     "license": "CORRIDOR KEY LICENCE 2.0（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/nikopueringer/CorridorKey2.0",
     "source_note": "权重在 models/CorridorKey2.0/（含 foundations/ 三个基础模型），官方推理代码 vendored 在 modules/modelzoo/ck2_vendor/。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "matanyone_e", "module": "matanyone2", "family": "matanyone_e",
     "rel_path": "MatAnyone-E/matanyone_e.pth",
     "name": "MatAnyone-E（高效版）", "file": "matanyone_e.pth", "size_mb": 125.66,
     "remark": "约126MB，MatAnyone2 高效版，高分辨率更快更省显存，需首帧蒙版（不连自动生成）",
     "license": "NTU S-Lab（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://github.com/Shuyun-Wang/MatAnyone-E",
     "source_note": "权重在 models/MatAnyone-E/，官方推理代码 vendored。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "sam2matting_tiny", "module": "matanyone2", "family": "sam2matting",
     "rel_path": "SAM2Matting/SAM2Matting-SAM2.1Tiny.pt",
     "name": "SAM2Matting（SAM2.1 Tiny）", "file": "SAM2Matting-SAM2.1Tiny.pt", "size_mb": 215.57,
     "remark": "约216MB，SAM2.1跟踪+matting头出软alpha，需首帧蒙版（不连自动生成）",
     "license": "CC BY-NC-SA 4.0（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/FudanCVL/SAM2Matting",
     "source_note": "权重在 models/SAM2Matting/，官方推理代码 vendored。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "sam2matting_base_plus", "module": "matanyone2", "family": "sam2matting",
     "rel_path": "SAM2Matting/SAM2Matting-SAM2.1Base+.pt",
     "name": "SAM2Matting（SAM2.1 Base+）", "file": "SAM2Matting-SAM2.1Base+.pt", "size_mb": 383.18,
     "remark": "约383MB，SAM2.1 Base+跟踪+matting头，画质更好，需首帧蒙版（不连自动生成）",
     "license": "CC BY-NC-SA 4.0（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/FudanCVL/SAM2Matting",
     "source_note": "权重在 models/SAM2Matting/，官方推理代码 vendored。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "sam2matting_sam3", "module": "matanyone2", "family": "sam2matting",
     "rel_path": "SAM2Matting/SAM2Matting-SAM3.pt",
     "name": "SAM2Matting（SAM3）", "file": "SAM2Matting-SAM3.pt", "size_mb": 3509.72,
     "remark": "约3.51GB，SAM3跟踪+matting头，需首帧蒙版（不连自动生成）",
     "license": "CC BY-NC-SA 4.0（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/FudanCVL/SAM2Matting",
     "source_note": "权重在 models/SAM2Matting/，官方推理代码 vendored。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "mam2_approx", "module": "matanyone2", "family": "mam2_approx",
     "rel_path": "mam2/mam2_main.pt",
     "name": "mam2 近似管线（SAM2.1大模型跟踪+MEMatte精修，非原版）", "file": "mam2_main.pt", "size_mb": 1035.48,
     "remark": "mam2近似实现（非官方驱动）：SAM2.1 Large跟踪出粗mask，MEMatte逐帧精修软alpha；不是mam2原版",
     "license": "见 Matting Anything 2 仓库", "url": None, "mirror_url": None,
     "manual_url": None,
     "source_note": "mam2_main.pt 在 models/mam2/（原版权重）；近似管线用 SAM2.1 Large + mam2/mam2_matter.pth。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "mam2_original", "module": "matanyone2", "family": "mam2_original",
     "rel_path": "mam2/mam2_main.pt",
     "name": "MAM2 原版（Matting Anything 2）", "file": "mam2_main.pt", "size_mb": 1035.48,
     "remark": "官方原版权重（哈希已核）+ 官方驱动（ChenyiZhang007/Matting-Anything-2，Apache-2.0）：PDD 学出来的 trimap + MSS 记忆隔离 + MEMatte 软 alpha；需首帧蒙版（不连自动生成）",
     "license": "见 Matting Anything 2 仓库（非商业）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/Chenyi007/Matting-Anything-2",
     "source_note": "mam2_main.pt + mam2_matter.pth 在 models/mam2/，官方实验权重，sha256 与官方 inference.yaml 锁定值一致；驱动为官方源码 vendored（commit 6b60ac0，Apache-2.0，见 modules/modelzoo/mam2_official_vendor）。",
     "sha256": "65e3c27060febae474af1662d3f3f038f024de17715595ca61045efb357603b2",
     "gated": False, "recommended": False},
    {"id": "auto_birefnet", "module": "automatting", "nodes": ["refFrame"], "family": "birefnet",
     "rel_path": "BiRefNet", "name": "BiRefNet 通用分割", "file": "BiRefNet", "dir": True, "size_mb": 444.47,
     "remark": "只连素材就能跑，整图自动出软alpha，1024输入", "license": "MIT",
     "url": None, "mirror_url": None, "manual_url": "https://huggingface.co/ZhengPeng7/BiRefNet",
     "source_note": "权重目录 models/BiRefNet/。", "sha256": None, "gated": False, "recommended": True},
    {"id": "auto_birefnet_hr", "module": "automatting", "nodes": ["refFrame"], "family": "birefnet",
     "rel_path": "BiRefNet_HR-matting", "name": "BiRefNet HR-Matting", "file": "BiRefNet_HR-matting", "dir": True, "size_mb": 444.47,
     "remark": "只连素材就能跑，发丝级软alpha，2048输入", "license": "MIT",
     "url": None, "mirror_url": None, "manual_url": "https://huggingface.co/ZhengPeng7/BiRefNet_HR-matting",
     "source_note": "权重目录 models/BiRefNet_HR-matting/。", "sha256": None, "gated": False, "recommended": False},
    {"id": "auto_lucida", "module": "automatting", "nodes": ["refFrame"], "family": "birefnet",
     "rel_path": "Lucida", "name": "Lucida", "file": "Lucida", "dir": True, "size_mb": 884.88,
     "remark": "只连素材就能跑，BiRefNet_HR微调发丝抠图，2048输入", "license": "MIT",
     "url": None, "mirror_url": None, "manual_url": "https://huggingface.co/egeorcun/lucida",
     "source_note": "权重目录 models/Lucida/。", "sha256": None, "gated": False, "recommended": False},
    {"id": "auto_rvm", "module": "automatting", "nodes": ["autoMatte"], "family": "rvm",
     "rel_path": "RVM/rvm_mobilenetv3.pth", "name": "RVM MobileNetV3（视频自动抠像）", "file": "rvm_mobilenetv3.pth", "size_mb": 15.22,
     "remark": "只连素材就能跑，逐帧时序抠像出前景+alpha，速度快", "license": "GPL-3.0",
     "url": None, "mirror_url": None, "manual_url": "https://github.com/PeterL1n/RobustVideoMatting",
     "source_note": "权重 models/RVM/rvm_mobilenetv3.pth。", "sha256": None, "gated": False, "recommended": False},
    {"id": "bmv2_mobilenetv2", "module": "automatting", "nodes": ["autoMatte"], "family": "bmv2",
     "rel_path": "BackgroundMattingV2/pytorch_mobilenetv2.pth", "name": "BackgroundMattingV2 MobileNetV2（需空背景）", "file": "pytorch_mobilenetv2.pth", "size_mb": 20.31,
     "remark": "素材+空背景plate出前景+alpha，固定机位效果好", "license": "见 BackgroundMattingV2 仓库",
     "url": None, "mirror_url": None, "manual_url": "https://github.com/PeterL1n/BackgroundMattingV2",
     "source_note": "权重 models/BackgroundMattingV2/。", "sha256": None, "gated": False, "recommended": False},
    {"id": "bmv2_resnet50", "module": "automatting", "nodes": ["autoMatte"], "family": "bmv2",
     "rel_path": "BackgroundMattingV2/pytorch_resnet50.pth", "name": "BackgroundMattingV2 ResNet50（需空背景）", "file": "pytorch_resnet50.pth", "size_mb": 161.36,
     "remark": "素材+空背景plate出前景+alpha，ResNet50画质版", "license": "见 BackgroundMattingV2 仓库",
     "url": None, "mirror_url": None, "manual_url": "https://github.com/PeterL1n/BackgroundMattingV2",
     "source_note": "权重 models/BackgroundMattingV2/。", "sha256": None, "gated": False, "recommended": False},
    {"id": "pixelmatte_prx7b", "module": "vitmatte", "nodes": ["refine"], "family": "pixelmatte",
     "rel_path": "PixelMatte-PRX-7B-FP8", "name": "PixelMatte PRX-7B FP8（trimap精修）", "file": "PixelMatte-PRX-7B-FP8", "dir": True, "weight_file": "pixelmatte_prx_7b_fp8.safetensors", "size_mb": 7654.55,
     "remark": "FP8单文件（本地由bf16转换），像素空间DiT单步出alpha；主体裁剪+面积封顶可调；粗蒙版自动生成trimap",
     "license": "Apache-2.0", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/WhiteYC/PixelMatte",
     "source_note": "权重 models/PixelMatte-PRX-7B-FP8/pixelmatte_prx_7b_fp8.safetensors（2026-12-22 本地由 PRX bf16 转换，来源见同目录下载地址.txt），官方代码 vendored。bf16 原件备份在 F:\\MatteBox\\archive\\models\\PixelMatte-PRX-7B。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "pixelmatte_hidream8b", "module": "vitmatte", "nodes": ["refine"], "family": "pixelmatte",
     "rel_path": "PixelMatte-HiDream-8B-FP8", "name": "PixelMatte HiDream-8B FP8（trimap精修）", "file": "PixelMatte-HiDream-8B-FP8", "dir": True, "weight_file": "pixelmatte_hidream_8b_fp8.safetensors", "size_mb": 7033.7,
     "remark": "约6.5GB FP8单文件，原生短边2048；粗蒙版自动生成trimap",
     "license": "Apache-2.0（HiDream骨干MIT）", "url": None, "mirror_url": None,
     "manual_url": "https://huggingface.co/1038lab/PixelMatte",
     "source_note": "权重目录 models/PixelMatte-HiDream-8B-FP8/pixelmatte_hidream_8b_fp8.safetensors（1038lab FP8版），官方代码 vendored，LICENSE在目录内。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "lama", "module": "inpaint", "family": "lama",
     "rel_path": "LaMa/big-lama/models/best.ckpt", "name": "LaMa（擦除修复）", "file": "best.ckpt", "size_mb": 410.05,
     "remark": "素材+擦除蒙版出修复整图，FFC大感受野，擦标记/道具好用", "license": "Apache-2.0",
     "url": None, "mirror_url": None, "manual_url": "https://github.com/advimman/lama",
     "source_note": "权重 models/LaMa/big-lama/models/best.ckpt。",
     "sha256": None, "gated": False, "recommended": True},
    {"id": "powerpaint_v2_1", "module": "inpaint", "family": "powerpaint",
     "rel_path": "PowerPaint-v2-1", "name": "PowerPaint v2-1（文本引导擦除/重绘）", "file": "PowerPaint-v2-1", "dir": True, "size_mb": 3544.37,
     "remark": "素材+擦除蒙版+可选文本提示，扩散重绘，慢但能生成内容", "license": "见 PowerPaint 仓库",
     "url": None, "mirror_url": None, "manual_url": "https://huggingface.co/JunhaoZhuang/PowerPaint-v2-1",
     "source_note": "权重目录 models/PowerPaint-v2-1/（BrushNet+SD1.5底座）。",
     "sha256": None, "gated": False, "recommended": False},
    {"id": "inspyrenet", "module": "automatting", "nodes": ["autoMatte"], "family": "inspyrenet",
     "rel_path": "InSPyReNet", "name": "InSPyReNet（无权重，未接入）", "file": "InSPyReNet", "dir": True, "size_mb": None,
     "remark": "F盘只有下载地址文本、没有权重文件，接不了；下到权重放 models/InSPyReNet/ 后再接",
     "license": "见 InSPyReNet 仓库", "url": None, "mirror_url": None,
     "manual_url": "https://github.com/plemeri/InSPyReNet",
     "source_note": "models/InSPyReNet/ 里只有下载地址.txt。",
     "sha256": None, "gated": False, "recommended": False},
]


# 每条记录字段补齐：没写 extra/manual 的默认空，调用方不用到处 .get 猜。
for _item in MODELS:
    _item.setdefault("dir", False)
    _item.setdefault("rel_path", None)
    _item.setdefault("extra_mirror_urls", [])
    _item.setdefault("manual_url", None)
    _item.setdefault("manual_mirror_url", None)
    _item.setdefault("source_note", "")
    _item.setdefault("nodes", [])  # 空 = 按 module 归属；非空 = 只在这些节点出现


def download_urls(model):
    """下载源顺序：国外官方源 → 国内镜像 → 更多国内镜像，去重保序。
    下载器按这个顺序逐个试，失败自动切下一个（见 download_manager）。"""
    urls = []
    for url in ([model.get("url"), model.get("mirror_url")]
                + list(model.get("extra_mirror_urls") or [])):
        if url and url not in urls:
            urls.append(url)
    return urls


def by_id(model_id):
    """按 id 取一条记录，找不到返回 None（调用方要报清楚错，不猜）。"""
    for item in MODELS:
        if item["id"] == model_id:
            return item
    return None


def by_module(module):
    """某模块下的全部模型（界面下拉用）。"""
    return [item for item in MODELS if item["module"] == module]


def recommended_id(module):
    """某模块默认推荐的模型 id，没有就返回第一个。"""
    for item in MODELS:
        if item["module"] == module and item.get("recommended"):
            return item["id"]
    items = by_module(module)
    return items[0]["id"] if items else None
