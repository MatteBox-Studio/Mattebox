# 抠像模块（MatAnyone 1 / MatAnyone 2）

- 环境：Python 3.10+，torch（CUDA 12.8+），
  `git clone https://github.com/pq-yang/MatAnyone2 && pip install -e .`
- 权重：放 `models/matanyone2/` 里，不放这里。MatAnyone 1（matanyone.pth）
  和 MatAnyone 2（matanyone2.pth）网络结构与权重键一致，共用同一个
  runner，按文件名区分权重。
- 协议注意：MatAnyone 2 是 NTU S-Lab 1.0，非商业才能用。
- 入口：`runner.py`。缺这个文件夹：抠像页置灰。
- VideoMaMa 还没接进 runner（模型目录里标成不支持，下拉不列；另需 SVD
  基础模型约 20GB，5060 Ti 上未验证）。RVM 也没接通（桥直接报
  RVM_NOT_IMPLEMENTED）。
