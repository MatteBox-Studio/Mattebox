"""
A helper function to get a default model for quick testing

MatteBox vendor 修改（相对官方）：
1. 用 initialize_config_module 指向 vendor 包内的 config，可重复调用、
   不依赖当前工作目录；官方 initialize(config_path="../config") 在同一
   进程第二次调用会因 Hydra 全局状态报错。
2. 强制 model.pretrained_resnet=False：官方 base.yaml 没写这一项，
   big_modules 默认 True，建网时会联网下载 ResNet18/50 预训练权重；
   完整权重 matanyone_e.pth 已含两个编码器，严格加载会覆盖，离线
   环境必须禁止这次下载（与现有 MatAnyone 节点同一口径）。
3. torch.load 加 weights_only=True、map_location="cpu" 后再搬到
   device，权重下坏/下错时 strict=True 直接报错，不静默跳键。
"""
from omegaconf import open_dict
from hydra import compose, initialize_config_module

import torch
from matanyone_e.model.matanyone_e import MatAnyoneE


def get_matanyone_e_model(ckpt_path, device=None) -> MatAnyoneE:
    if device is None:
        device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    with initialize_config_module(
            config_module="matanyone_e.config", version_base="1.3"):
        cfg = compose(config_name="eval_matanyone_config")
    with open_dict(cfg):
        cfg['weights'] = ckpt_path
        cfg.model.pretrained_resnet = False

    matanyone_e = MatAnyoneE(cfg, single_object=True)
    model_weights = torch.load(
        ckpt_path, map_location="cpu", weights_only=True)
    matanyone_e.load_state_dict(model_weights, strict=True)
    return matanyone_e.to(device).eval()
