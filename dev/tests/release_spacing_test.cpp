#include <QtTest>
#include <QAbstractButton>
#include <QAbstractTextDocumentLayout>
#include <QFontMetricsF>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include "runtime/runtime_paths.h"
#include "ui/controls/action_button.h"
#include "ui/controls/markdown_view.h"
#include "ui/controls/release_notes_view.h"
#include "ui/theme/theme.h"

class ReleaseSpacingTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    static QString fixture(int count){
        QString text;
        for(int i=0;i<count;++i)text+=QString("## v%1 (2026-10-20)\n\nSelectable update body.\n\n").arg(count-i);
        return text;
    }
    static QList<ActionButton *> buttons(ReleaseNotesView &view){
        QList<ActionButton *> result;
        for(auto *item:view.findChildren<QAbstractButton *>())
            if(auto *button=dynamic_cast<ActionButton *>(item))result.append(button);
        std::sort(result.begin(),result.end(),[](auto *a,auto *b){return a->y()<b->y();});
        return result;
    }
    static void verifyHeaderMetrics(ReleaseNotesView &view){
        const int datePixels=Theme::auxiliaryFontPixels();
        const QFontMetricsF version(Theme::font(Theme::headingFontPixels()),view.viewport()),date(Theme::font(datePixels),view.viewport());
        const qreal offset=100*((version.capHeight()-date.capHeight())/2-Theme::dp(1))/Theme::dp(datePixels);
        for(auto block=view.document()->begin();block.isValid();block=block.next()){
            if(block.userState()<1)continue;
            const auto bounds=view.document()->documentLayout()->blockBoundingRect(block);
            const auto line=block.layout()->lineAt(0);
            const qreal center=bounds.top()+line.y()+line.ascent()-version.capHeight()/2-view.verticalScrollBar()->value();
            for(auto *button:buttons(view))if(button->objectName()==QString("releaseSection%1Button").arg(block.userState()-1))
                QVERIFY(qAbs(button->y()+button->height()/2.-center)<=.51);
            QCOMPARE(block.blockFormat().topMargin(),qreal(Theme::dp(Theme::controlSpacing+4)));
            QCOMPARE(block.blockFormat().bottomMargin(),qreal(Theme::dp(Theme::controlSpacing+4)));
            for(auto fragment=block.begin();!fragment.atEnd();++fragment)
                if(fragment.fragment().charFormat().font().pixelSize()==Theme::dp(datePixels)&&!fragment.fragment().text().trimmed().isEmpty())
                    QVERIFY(qAbs(fragment.fragment().charFormat().baselineOffset()-offset)<.01);
            const auto next=block.next();
            if(next.isValid()&&next.userState()>0){
                const auto following=view.document()->documentLayout()->blockBoundingRect(next);
                const auto lastLine=block.layout()->lineAt(block.layout()->lineCount()-1);
                const qreal flowBottom=bounds.top()+lastLine.y()+lastLine.height();
                QVERIFY(qAbs(following.top()-flowBottom-Theme::dp(Theme::controlSpacing+4))<=1.);
            }
        }
    }
private slots:
    void initTestCase(){QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));}
    void cleanup(){Theme::setScalePercent(100);}
    void collapsedEnvelope_data(){
        QTest::addColumn<int>("scale");QTest::addColumn<int>("count");
        for(int scale:{85,100,150,200})for(int count:{1,2,3})
            QTest::newRow(qPrintable(QString("%1-%2").arg(scale).arg(count)))<<scale<<count;
    }
    void collapsedEnvelope(){
        QFETCH(int,scale);QFETCH(int,count);Theme::setScalePercent(scale);
        QWidget host;host.resize(1000,1100);QVBoxLayout layout(&host);
        ReleaseNotesView view;view.setFitToContent(true);layout.addWidget(&view);layout.addStretch();
        view.setMarkdownText(fixture(count));host.show();
        QTRY_COMPARE(view.height(),view.sizeHint().height());
        const auto visible=buttons(view);QCOMPARE(visible.size(),count);
        const int top=visible.first()->y();
        const int bottom=view.viewport()->height()-visible.last()->y()-visible.last()->height();
        QCOMPARE(top,Theme::dp(8));QCOMPARE(bottom,top+Theme::dp(Theme::controlSpacing));
        QCOMPARE(view.sizeHint().height(),qCeil(view.document()->size().height())+2*view.frameWidth());
        QVERIFY(view.minimumSizeHint().height()<=view.sizeHint().height());
        QCOMPARE(view.verticalScrollBar()->maximum(),0);verifyHeaderMetrics(view);
        view.selectAll();QVERIFY(view.textCursor().selectedText().contains("v1"));
        QVERIFY(!view.textCursor().selectedText().contains("Selectable update body"));
    }
    void expandedTailAndRestoredEnvelope_data(){
        QTest::addColumn<int>("scale");for(int scale:{85,100,150,200})QTest::newRow(qPrintable(QString::number(scale)))<<scale;
    }
    void expandedTailAndRestoredEnvelope(){
        QFETCH(int,scale);Theme::setScalePercent(scale);
        QWidget host;host.resize(1000,1100);QVBoxLayout layout(&host);
        ReleaseNotesView view;view.setFitToContent(true);layout.addWidget(&view);layout.addStretch();
        view.setMarkdownText(fixture(3));host.show();QTRY_COMPARE(view.height(),view.sizeHint().height());
        const int collapsed=view.height();view.toggleSection(2);
        QTRY_VERIFY(view.height()>collapsed);QVERIFY(view.sectionExpanded(2));
        QCOMPARE(view.document()->rootFrame()->frameFormat().bottomMargin(),view.document()->documentMargin()+Theme::dp(Theme::controlSpacing));
        QCOMPARE(buttons(view).first()->y(),Theme::dp(8));verifyHeaderMetrics(view);
        view.selectAll();QVERIFY(view.textCursor().selectedText().contains("Selectable update body"));
        view.toggleSection(2);QTRY_COMPARE(view.height(),collapsed);
        const auto visible=buttons(view);
        QCOMPARE(visible.first()->y()+Theme::dp(Theme::controlSpacing),view.viewport()->height()-visible.last()->y()-visible.last()->height());
    }
    void narrowWrapAndScrollRemainVirtualized_data(){expandedTailAndRestoredEnvelope_data();}
    void narrowWrapAndScrollRemainVirtualized(){
        QFETCH(int,scale);Theme::setScalePercent(scale);
        QWidget host;host.resize(300,400);QVBoxLayout layout(&host);
        ReleaseNotesView view;view.setFitToContent(true);layout.addWidget(&view);
        QString text=fixture(300);text.replace("## v","## Long release heading with a wrapped version v");
        view.setMarkdownText(text);host.show();QTRY_VERIFY(view.verticalScrollBar()->maximum()>0);
        QTRY_VERIFY(view.document()->begin().layout()->lineCount()>1);
        QVERIFY(buttons(view).size()<30);verifyHeaderMetrics(view);
        QPointer<ActionButton> first=buttons(view).first();
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QTRY_VERIFY(first.isNull());QVERIFY(buttons(view).size()<30);
        view.verticalScrollBar()->setValue(0);QTRY_COMPARE(buttons(view).first()->objectName(),QString("releaseSection0Button"));
        view.toggleSection(0);QVERIFY(view.sectionExpanded(0));
        host.resize(650,400);QTRY_VERIFY(view.viewport()->width()>500);
        view.toggleSection(0);QVERIFY(!view.sectionExpanded(0));verifyHeaderMetrics(view);
    }
    void fitMinimumDoesNotChangeOrdinaryMarkdown(){
        MarkdownView view;view.setMarkdownText("Short **selectable** Markdown.");
        const QSize ordinary=view.minimumSizeHint();
        view.setFitToContent(true);QVERIFY(view.minimumSizeHint().height()<=view.sizeHint().height());
        view.setFitToContent(false);QCOMPARE(view.minimumSizeHint(),ordinary);
        view.selectAll();QVERIFY(view.textCursor().selectedText().contains("selectable"));
    }
    void latestPreviewKeepsOrdinaryBottomPadding(){
        ReleaseNotesView view(nullptr,ReleaseNotesView::Scope::LatestVersion);
        view.setFitToContent(true);view.resize(600,300);view.setMarkdownText(fixture(2));view.show();
        QTRY_COMPARE(view.sectionCount(),1);QVERIFY(view.sectionExpanded(0));
        QCOMPARE(view.document()->rootFrame()->frameFormat().bottomMargin(),view.document()->documentMargin());
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ReleaseSpacingTest)
#include "release_spacing_test.moc"
