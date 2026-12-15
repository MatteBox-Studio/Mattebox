#pragma once

// 开关（44x24 药丸）：开是蓝色、关是灰色；置灰时整体变暗、点不动。
// 从旧的 mattebox_page_shared.h/.cpp 里拆出来——shared.cpp 超 1000 行了，
// 开关是独立小控件，单放一个文件（CC 2026-12-10：行数超了先拆文件）。

#include <QWidget>

namespace PageShared {

class Switch final : public QWidget {
    Q_OBJECT
public:
    explicit Switch(QWidget *parent = nullptr);
    bool isChecked() const { return m_checked; }
    void setChecked(bool checked);
signals:
    void toggled(bool checked);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    bool m_checked = false;
};

}  // namespace PageShared
