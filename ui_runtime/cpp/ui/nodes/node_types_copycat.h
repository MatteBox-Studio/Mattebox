#pragma once

// 样本训练/样本推理参数 schema（Nuke CopyCat/Inference 式）。
// 本文件被 node_types.h 在 detail 命名空间内 include，
// 只放这两个节点的参数表和页签划分，注册表仍在 node_types.h。

inline QVector<ParamDef> copycatTrainParams()
{
    // 照 Nuke CopyCat：主参数 / Advanced / Progress 三页。
    // 样本帧列表是 Json 参数（时间线标记写入），面板特殊卡片
    // 负责标记/跳转/删除，这里只登记键名供工程存读和桥透传。
    ParamDef samples{QStringLiteral("sample_frames"),
                     QStringLiteral("样本帧"),
                     QStringLiteral("样本"), ParamType::Json,
                     QJsonArray(), 0, 0, 1, {},
                     QStringLiteral("样本帧号列表：导入稀疏 alpha "
                                    "样本接 Ground Truth 后按实际"
                                    "帧号自动标记，直接点开始训练；"
                                    "手动标记只作可选增删。至少 2 "
                                    "帧，建议 6 帧起步。")};
    return {
        samples,
        pInt("epochs", "轮数（Epochs）", "训练", 10000, 1, 1000000,
             "总步数 = 轮数 x 样本对数 / 批大小。默认 10000，"
             "照 Nuke CopyCat；样本越少需要轮数越多。"),
        pInt("crop_size", "裁块大小（Crop Size）", "训练", 256, 32, 2048,
             "每步从样本帧随机裁的方块边长（像素）。默认 256，"
             "照 Nuke；裁块越大越吃显存、边缘上下文越全。"),
        pEnum("model_size", "模型大小（Model Size）", "训练", "medium",
              {opt("small", "Small（小，约210万权重）"),
               opt("medium", "Medium（中，约710万权重）"),
               opt("large", "Large（大，约1510万权重）")},
              "网络容量：越大越能记住细节，也越慢、越容易把"
              "样本里的噪声一起记住。默认 Medium，照 Nuke。"),
        pEnum("batch_size_type", "批大小方式（Batch Size）", "训练",
              "auto",
              {opt("auto", "Auto（按空闲显存自动）"),
               opt("manual", "Manual（手动 4–16）")},
              "Auto 按空闲显存估批大小；手动填 4–16 且不能"
              "超过样本对数。"),
        pInt("batch_size", "手动批大小", "训练", 8, 4, 16,
             "批大小方式选 Manual 时生效：4–16，且不能超过"
             "样本对数，超了训练会报错并给出范围。"),
        pBool("use_gpu", "有 GPU 时使用（Use GPU if available）",
              "训练", true,
              "开：用本地 GPU 训练/推理；关：走 CPU（慢很多，"
              "只适合排障）。"),
        pPath("data_dir", "数据目录（Data Directory）", "训练",
              "检查点 .mbcat、三联预览图和训练记录存这里。"
              "留空 = 节点输出目录下的 copycat/<节点名>。"
              "点「打开模型路径」在资源管理器打开这个目录；"
              "把本节点拖到样本推理节点/其模型路径框上，"
              "自动把这里最新 *_latest.mbcat 填进推理节点。"),
        pBool("keep_checkpoints", "保留检查点", "训练", false,
              "关（默认）：训练成功完成后自动删除中间检查点"
              "和三联预览图，只留 latest 模型和训练记录，"
              "文件夹不堆文件。开：全部保留，可对比不同"
              "步数效果。训练失败/中断不清理，保留现场"
              "续训；latest 永远不删。"),
        pEnum("initial_weights", "初始权重（Initial Weights）",
              "高级", "none",
              {opt("none", "None（从零训）"),
               opt("checkpoint", "Checkpoint（从检查点接着训）")},
              "从零训，或选一个已有 .mbcat 检查点当起点"
              "（模型大小必须和检查点一致）。"),
        pPath("checkpoint_file", "检查点文件（Checkpoint File）",
              "高级",
              "初始权重选 Checkpoint 时填的 .mbcat 文件。"),
        pInt("checkpoint_interval",
             "检查点间隔（Checkpoint Interval）", "高级",
             1000, 1, 1000000,
             "每多少步存一次检查点 .mbcat（步）。默认 1000，"
             "照 Nuke；取消训练时已存的检查点保留。"),
        pInt("contact_sheet_interval",
             "预览图间隔（Contact Sheet Interval）", "高级",
             100, 1, 1000000,
             "每多少步刷一次三联预览图（输入/正确答案/当前"
             "输出）。默认 100，照 Nuke。"),
        pBool("multi_resolution",
              "多分辨率训练（Use Multi-Resolution Training）",
              "高级", true,
              "先低分辨率学大形、再全分辨率学边缘，收敛更稳。"
              "默认开，照 Nuke。"),
        pDouble("loss_smoothness", "曲线平滑（Smoothness）", "进度",
                0.6, 0.0, 0.99, 0.01,
                "Loss 曲线显示平滑系数，默认 0.6，照 Nuke；"
                "只影响显示，不影响训练。"),
        pBool("loss_log_scale", "对数坐标（Log Scale）", "进度",
              false, "Loss 曲线纵轴用对数坐标。默认关，照 Nuke。"),
        pBool("loss_show_original",
              "显示原始曲线（Show Original Curve）", "进度", true,
              "平滑曲线之外同时显示原始 Loss 曲线。默认开，"
              "照 Nuke。"),
    };
}

inline QVector<ParamDef> copycatInferenceParams()
{
    // 照 Nuke Inference：Model File + 只读通道 + FP16 优化开关。
    return {
        pPath("model_file", "模型文件（Model File）", "模型",
              "样本训练产出的 .mbcat 模型文件。把 .mbcat "
              "拖进路径框或拖到本节点上自动填入；也可以把"
              "样本训练节点拖到本节点/路径框上，自动找它"
              "数据目录里最新 *_latest.mbcat 填入。换文件"
              "会自动重算当前帧预览。"),
        pBool("optimize_speed_memory",
              "速度与显存优化（Optimize for Speed and Memory）",
              "模型", false,
              "FP16 半精度推理：更快、更省显存，alpha 可能有"
              "细微差别。默认关，照 Nuke。"),
        pBool("use_gpu", "有 GPU 时使用（Use GPU if available）",
              "模型", true,
              "开：用本地 GPU 推理；关：走 CPU（慢很多，"
              "只适合排障）。"),
    };
}

inline QVector<ParamTabDef> copycatTrainTabs()
{
    // 照 Nuke CopyCat：主参数 / Advanced / Progress。
    return {{QStringLiteral("训练"),
             {QStringLiteral("样本"), QStringLiteral("训练")}},
            {QStringLiteral("高级（Advanced）"),
             {QStringLiteral("高级")}},
            {QStringLiteral("进度（Progress）"),
             {QStringLiteral("进度")}}};
}

