#pragma once

// Fusion 风格时间轴：上行刻度尺（帧号 + 播放头 + 入/出范围，
// 可点、可拖），下行左只有入点/出点，下行右是运输按钮
// （只有一套）+ 绿色主按钮。拖刻度尺切帧时发 frameChanged，
// 页面按帧号换预览图；改范围发 rangeChanged。
// 从 mattebox_page_shared.h/.cpp 里拆出来单独成文件。

#include <QWidget>
#include <QPair>
#include <QSet>

#include "../controls/action_button.h"  // TimelineBar::makeTransportButton 的默认参数要用 ActionButton::Appearance 的完整定义，光前置声明不够。

class QLabel;
class NumberInput;
class QAction;
class QShortcut;
class UiSchedule;

namespace PageShared {

class TimelineBar final : public QWidget {
    Q_OBJECT
public:
    // 时间轴主按钮的状态（CC 2026-12-10 第 3 轮：开始按钮搬到时间轴行
    // 最右边）：Hidden 全藏（别的页）；Idle 绿色“▶ 开始抠像”；
    // Running “❚❚ 暂停”+“✕ 取消”；Paused “▶ 继续”+“✕ 取消”。
    enum PrimaryState { PrimaryHidden = 0, PrimaryIdle, PrimaryRunning,
                        PrimaryPaused };
    explicit TimelineBar(QWidget *parent = nullptr);
    // totalFrames：总帧数；frameDir：帧文件夹（有就取缩略图，没有就只显示帧号）。
    void setFrames(int totalFrames, const QString &frameDir, double fps, int origin = 0);
    int origin() const { return m_origin; }
    int localFrame() const { return m_frame - m_origin; }
    bool hasRange() const { return m_hasRange; }
    void setFrame(int frame);
    int frame() const { return m_frame; }
    // 渲染范围（in/out）：默认整段；播放在范围内循环（开了循环时），
    // 跳到开头/结尾跳的是范围两端；抠像/预览用这个范围。
    void setRange(int inFrame, int outFrame);
    // 单独改一端：入点钳到出点为止、出点钳到入点为止，
    // 不顶走另一端（打字/拖数字/拖标尺都走这里）。
    void setInFrame(int inFrame);
    void setOutFrame(int outFrame);
    // 运行中只锁入/出点，允许移动时间针预览。
    void setRangeLocked(bool locked);
    // segments：传播段范围（本地帧 lo..hi 含端点），标尺上画色带；
    // marks 是锚点旗标（reference 基准帧绿、修正帧黄），lost 红标。
    void setTracking(const QList<int> &frames, const QList<int> &marks,
                     int reference, const QSet<int> &pending,
                     const QList<int> &lost = {},
                     const QList<QPair<int, int>> &segments = {});
    // Roto 工具激活时 [] 恒调笔刷：关掉标尺的 [] 逐帧快捷键
    // （左右方向键逐帧不受影响），防焦点不在画布时误跳帧。
    void setBracketFrameStepEnabled(bool enabled);
    bool rangeLocked() const { return m_rangeLocked; }
    // 有效入/出（钳到当前总帧数内，显示/播放用）；inFrame/
    // outFrame 是用户定的原始值，切到帧数少的节点不被钳写掉，
    // 保存工程也存原始值。
    int effectiveInFrame() const;
    int effectiveOutFrame() const;
    // 范围复位成整段（新建工程用；setFrames 不再自己重置范围）。
    void resetRange();
    int inFrame() const { return m_in; }
    int outFrame() const { return m_out; }
    int totalFrames() const { return m_total - m_origin; }
    double fps() const { return m_fps; }
    bool isPlaying() const { return m_playing; }
    int direction() const { return m_direction; }
    bool loop() const;
    void setLoop(bool on);
    // 主按钮：别的页默认全藏；抠像页开 Idle，跑起来切 Running/Paused。
    void setPrimaryState(PrimaryState state);
    PrimaryState primaryState() const { return m_primaryState; }
    void setPrimaryEnabled(bool enabled);
    // 开始按钮悬浮提示：禁用时把置灰原因写进去（没装模型等）。
    void setPrimaryStartToolTip(const QString &tip);
    // 主按钮文案：默认是抠像页那套（开始抠像 / 暂停 / 继续 / 取消）；
    // 别的页开主按钮时按自己的动作改（开始跟踪 / 开始精修 / 开始导出），
    // 不改就别调——别把“开始抠像”原样留在别的页上。
    void setPrimaryLabels(const QString &start, const QString &startTooltip,
                          const QString &pause, const QString &pauseTooltip,
                          const QString &resume, const QString &resumeTooltip,
                          const QString &cancel, const QString &cancelTooltip);
public slots:
    // 快捷键入口（Fusion 9.0.2）：播放/暂停、倒放/正放、停播、逐帧、
    // 跳 10 帧、到范围两端。页里建 QShortcut 直接连这些槽。
    void playPause();
    void playForward();
    void playReverse();
    void stopPlayback();
    void stepFrame(int delta);
    void jumpFrames(int delta);
    void jumpToRangeStart();
    void jumpToRangeEnd();
protected:
    // 入/出点框获焦全选：直接打多位数替换旧值，不用先删。
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void frameChanged(int frame);
    void rangeChanged(int inFrame, int outFrame);
    void primaryStartClicked();
    void primaryPauseClicked();
    void primaryResumeClicked();
    void primaryCancelClicked();

private slots:
    void onPlayToggled();
    void onTick();
    void onStepFrame(int delta);
    void onJumpToStart();
    void onJumpToEnd();
    void onLoopToggled(bool on);
    void onRulerSeek(int frame);
    void onRulerRangeChanged(int inFrame, int outFrame);

private:
    void updateLabels();
    void updatePlayButtons();
    void updatePrimaryButtons();
    // 下行按字体高度排：左侧入/出点框和读数保持行高，运输按钮背景 = 图形 + 四周 5px，
    // 整行控件与图标垂直居中对齐。
    void applyRowMetrics();
    // 第 4 轮：运输按钮 / 主按钮是模板 ActionButton（QAction 驱动），
    // 入/出点是模板 NumberInput；下行左不再有帧号 / 帧率 / 时间码 /
    // 蓝色帧号 pill（CC：第 4 轮全删掉），只留入点 / 出点。
    // 主按钮颜色走模板：开始 / 继续是 ActionButton::Success（绿），
    // 暂停是 Primary（蓝），取消是 Danger（红）。
    ActionButton *makeTransportButton(QAction *action,
                                      ActionButton::Appearance appearance =
                                          ActionButton::Appearance::Plain);
    void setPlaying(bool playing, int direction);

    ActionButton *m_jumpStartButton = nullptr;  // 跳到范围开头（|◀◀）
    ActionButton *m_prevButton = nullptr;       // 上一帧（◀◀）
    ActionButton *m_reverseButton = nullptr;    // 倒放（◀，播放中变 ■）
    QAction *m_reverseAction = nullptr;
    ActionButton *m_forwardButton = nullptr;    // 正放（▶，播放中变 ■）
    QAction *m_forwardAction = nullptr;
    ActionButton *m_nextButton = nullptr;       // 下一帧（▶▶）
    ActionButton *m_jumpEndButton = nullptr;    // 跳到范围结尾（▶▶|）
    ActionButton *m_loopButton = nullptr;  // 循环开关
    QAction *m_loopAction = nullptr;
    QWidget *m_ruler = nullptr;       // 刻度尺：帧号 + 播放头 + 入/出范围
    QList<QShortcut *> m_bracketShortcuts;  // [] 逐帧（Roto 时禁用）
    QLabel *m_inLabel = nullptr;
    QLabel *m_outLabel = nullptr;
    NumberInput *m_inSpin = nullptr;  // 范围起点（入点）
    NumberInput *m_outSpin = nullptr;  // 范围终点（出点）
    QLabel *m_frameLabel = nullptr;  // 当前帧读数（第 X / 共 Y 帧）
    ActionButton *m_primaryStart = nullptr;   // 绿色“▶ 开始抠像”
    QAction *m_primaryStartAction = nullptr;
    ActionButton *m_primaryPause = nullptr;   // “❚❚ 暂停”
    QAction *m_primaryPauseAction = nullptr;
    ActionButton *m_primaryResume = nullptr;  // “▶ 继续”
    QAction *m_primaryResumeAction = nullptr;
    ActionButton *m_primaryCancel = nullptr;  // “✕ 取消”
    QAction *m_primaryCancelAction = nullptr;
    PrimaryState m_primaryState = PrimaryHidden;
    bool m_primaryPauseEnabled = true;  // 暂停标签传空串的页（导入）不显示暂停/继续
    UiSchedule *m_timer = nullptr;
    int m_frame = 0;
    int m_origin = 0;
    int m_total = 0;
    int m_in = 0;
    int m_out = 0;
    bool m_hasRange = false;  // 用户/工程定过范围后 setFrames 不重置
    bool m_rangeLocked = false; // 任务运行中锁入/出点+标尺
    double m_fps = 25.0;
    bool m_playing = false;
    int m_direction = 1;  // 1 正放，-1 倒放
};
}  // namespace PageShared
