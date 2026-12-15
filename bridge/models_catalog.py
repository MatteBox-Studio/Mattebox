# -*- coding: utf-8 -*-
"""MatteBox 模型目录：所有支持的模型，下拉菜单的数据来源。

每条记录的字段：
  id          模型在 MatteBox 里的稳定编号（界面下拉和桥方法都用它）
  module      所属模块，也是 models/<module>/ 子文件夹名
  name        界面下拉里显示的名字
  file        权重文件名（下载后放在 models/<module>/ 里）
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
        "family": "sam3",
        "name": "SAM3.1（facebook/sam3.1）",
        "file": "sam3.1_multiplex.pt", "size_mb": None,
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
    # ---- 精修：ViTMatte / MEMatte / BiRefNet ----
    {
        "id": "vitmatte_small", "module": "vitmatte",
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
        "id": "vitmatte_base", "module": "vitmatte",
        "family": "vitmatte",
        "name": "vitmatte-base-composition-1k",
        "file": "ViTMatte_B_DIS.pth", "size_mb": 387,
        "remark": "387MB，大版，慢一点，头发丝更细，推荐",
        "license": "MIT（模型卡 Apache-2.0）",
        "url": "https://huggingface.co/lcolok/ViTMatte/resolve/main/ViTMatte_B_DIS.pth",
        "mirror_url": "https://hf-mirror.com/lcolok/ViTMatte/resolve/main/ViTMatte_B_DIS.pth",
        "source_note": "国外源 HF lcolok/ViTMatte；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": True,
    },
    {
        "id": "mematte_vits", "module": "vitmatte",
        "family": "mematte",
        "name": "MEMatte ViT-S",
        "file": "mam2_matter.pth", "size_mb": 117,
        "remark": "约117MB，S 版快，高分辨率备选",
        "license": "见 Matting Anything 2 仓库",
        "url": "https://huggingface.co/Chenyi007/Matting-Anything-2/resolve/main/mam2_matter.pth",
        "mirror_url": "https://hf-mirror.com/Chenyi007/Matting-Anything-2/resolve/main/mam2_matter.pth",
        "source_note": "国外源 HF Chenyi007/Matting-Anything-2 的 mam2_matter.pth；国内兜底 hf-mirror 同仓库同文件。",
        "sha256": None, "gated": False, "recommended": False,
    },
    {
        "id": "mematte_vitb", "module": "vitmatte",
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
        "id": "birefnet", "module": "vitmatte",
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
]


# 每条记录字段补齐：没写 extra/manual 的默认空，调用方不用到处 .get 猜。
for _item in MODELS:
    _item.setdefault("extra_mirror_urls", [])
    _item.setdefault("manual_url", None)
    _item.setdefault("manual_mirror_url", None)
    _item.setdefault("source_note", "")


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
