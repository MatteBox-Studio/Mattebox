# 抠像模块（MatAnyone 2 / MatAnyone 1 / VideoMaMa）

- 环境：Python 3.10+，torch（CUDA 12.8+），
  `git clone https://github.com/pq-yang/MatAnyone2 && pip install -e .`
- 权重：放 `models/matanyone2/` 里，不放这里。
- 协议注意：MatAnyone 2 是 NTU S-Lab 1.0，非商业才能用。
- 入口：`runner.py`。缺这个文件夹：抠像页置灰。
- VideoMaMa 还要另下 SVD 基础模型，显存要求很高，5060 Ti 上未验证。
