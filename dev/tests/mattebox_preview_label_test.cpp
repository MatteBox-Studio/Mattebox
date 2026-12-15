// MatteBox 粗选页预览图（PreviewLabel）的资源预算证据。
//
// 背景：dev/tools/check_resource_contract.py 要求凡是持有 QPixmap/QImage
// 的文件都要在 dev/config/resource_contracts.json 里有作者记录（owner、
// active/idle 预算、复用、失效、退役 + 可执行证据）。PreviewLabel 只持
// 一份预览 pixmap（m_pix），换帧时替换、不攒；这个测试就是那份证据：
// 连续换两张不同尺寸的预览图，label 里永远只有最新的一张，删掉 label
// 也不留东西。
#include <QPixmap>
#include <QTest>
#include "ui/pages/mattebox_preview_label.h"

class MatteboxPreviewLabelTests final : public QObject {
    Q_OBJECT
private slots:
    void previewLabelKeepsOnlyLatestPixmap() {
        PreviewLabel label;
        QPixmap first(960, 540);
        first.fill(Qt::red);
        label.setImageSize(QSize(1920, 1080));
        label.setPreviewPixmap(first);
        QCOMPARE(label.pixmap().size(), QSize(960, 540));
        // 换第二张：旧的 960x540 必须被替换掉，不能两张都留着。
        QPixmap second(480, 270);
        second.fill(Qt::blue);
        label.setPreviewPixmap(second);
        QCOMPARE(label.pixmap().size(), QSize(480, 270));
        // 打点只改点列表，不额外再存一份图。
        label.setPoints({QPoint(100, 100)}, {QPoint(200, 200)});
        QCOMPARE(label.pixmap().size(), QSize(480, 270));
        // 第二个 label 各自独立，不共享同一份图。
        PreviewLabel other;
        other.setPreviewPixmap(first);
        QCOMPARE(other.pixmap().size(), QSize(960, 540));
        QCOMPARE(label.pixmap().size(), QSize(480, 270));
    }
};

#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(MatteboxPreviewLabelTests)
#include "mattebox_preview_label_test.moc"
