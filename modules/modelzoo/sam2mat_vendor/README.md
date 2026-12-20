# sam2mat_vendor

SAM2Matting（FudanCVL）官方代码的最小 vendor，只搬官方相对上游
SAM2/SAM3 改动的部分，上游本体用 pip 已装的 SAM-2==1.0 / sam3==0.1.0。

## 来源与许可证

- 上游：https://github.com/FudanCVL/SAM2Matting（本地克隆 repos/SAM2Matting）
- 许可证：CC BY-NC 4.0，见 LICENSE（Copyright (c) 2026 FudanCVL）。
  注意：是 BY-NC，不是 BY-NC-SA。非商业使用，MatteBox 非商业定位下可用，
  分发时保留 LICENSE 与署名。

## vendor 范围与理由

官方仓库整包带了改过的 sam2/ 与 sam3/ 副本（约 3.6MB 源码），但相对
上游的改动只有：

| 官方文件 | 改动 | 本 vendor 对应 |
|---|---|---|
| sam2/modeling/sam2matting_base.py | SAM2Base 子类挂 alpha 头 | alpha_heads.py 的 AlphaHeadsMixin |
| sam3/model/sam3_tracker_base.py | Sam3TrackerBase 里标 SAM3Matting 的同一套头 | 同上（结构/键名一致，共用一份） |
| sam2/sam2matting_video_predictor.py | 单帧推理多算 alpha、propagate 多 yield alpha | sam2_predictor.py 覆写两个方法 |
| sam3/model/sam3matting_video_predictor.py | add_new_mask 二值化、propagate 多算 alpha、拼 tracker | sam3_predictor.py 覆写 + 构造 |
| sam2/build_sam.py + sam2/configs/sam2matting-*.yaml | hiera tiny/base+ 配置 | sam2_predictor.py 按 yaml 原值直接构造 pip 的 sam2 类 |

没搬的：sam2/sam3 本体、TRT 编译路径（utils/trt.py，要 torch-tensorrt，
PC 没装也不需要）、interactive/image predictor、demo。

## 与官方的差异

1. SAM2 版 _run_single_frame_inference 保持 pip 版 2 元组返回，
   alpha 放进 current_out["alpha"]，pip 版 add_new_mask 不用改；
   官方版改成 4 元组并连带改了所有解包处。
2. fill_hole_area 官方 build 设 8，这里设 0：它要 sam2 的 _C 扩展，
   离线装的包没编（现有粗选 engine 同样关掉），只少填小洞。
3. propagate 去掉 tqdm（PC 环境未确认装了），进度由 runner 报。
4. checkpoint 加载官方只 print missing/unexpected；这里 alpha 头
   缺键直接报错（随机头出的 alpha 是假的），其余键名差异打 stderr。
5. SAM3 版 propagate yield 的 alpha 是 tensor（官方转 numpy），
   runner 两种都认。

## checkpoint 口径

- Tiny/Base+：{model, optimizer, ...} 外壳，取 model 键 strict=False
  加载到 predictor（含 alpha 头）。
- SAM3：同外壳，model 里 detector.backbone.vision_backbone.* 改前缀
  backbone.vision_backbone.*、tracker.* 去前缀，其余（检测器文本
  编码器等）丢弃，strict=False 加载。
- 都用 weights_only=True（官方同口径）。
