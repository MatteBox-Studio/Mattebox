#pragma once
#include <QBackingStore>
#include <QAbstractButton>
#include "ui/controls/app_dialog.h"
#include "ui/pages/component_library_page.h"

inline void verifyCatalogueDialogPartialPaint(){
    ComponentLibraryPage page(nullptr,3);
    page.resize(1000,850);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    for(const auto *name:{"Message","Input","Password","Confirm","Choice","Progress"}){
        QAbstractButton *trigger=nullptr;
        for(auto *button:page.findChildren<QAbstractButton *>())if(button->text()==QLatin1String(name)){trigger=button;break;}
        QVERIFY(trigger);trigger->click();
        QPointer<AppDialog> dialog=page.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        QVERIFY(!dialog->findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly));
        const auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);
        const QRect damage(panel->x()-24,panel->y(),16,panel->height());
        const auto expected=page.grab().toImage();
        for(int pass=0;pass<3;++pass){
            dialog->repaint(damage);
            const auto *backing=dynamic_cast<const QImage *>(page.backingStore()->paintDevice());QVERIFY(backing&&!backing->isNull());
            const qreal dpr=expected.devicePixelRatio();
            for(int y=qCeil(damage.top()*dpr);y<qFloor(damage.bottom()*dpr);++y)
                for(int x=qCeil(damage.left()*dpr);x<qFloor(damage.right()*dpr);++x)
                    QCOMPARE(backing->pixel(x,y),expected.pixel(x,y));
        }
        dialog->close();QTRY_VERIFY(dialog.isNull());
    }
}
#include <QPainter>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QtTest>
#include "ui/controls/file_tree.h"
#include "ui/controls/file_viewport_fade.h"
#include "ui/controls/surface.h"
#include "ui/theme/theme.h"

inline void verifyFileFadeBackgroundComposition(){
    const bool previous=Theme::dark;
    for(bool night:{false,true}){
        Theme::setDark(night);Surface surface(Surface::Kind::Settings);surface.resize(500,400);
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        for(int i=0;i<80;++i)model.appendRow(new QStandardItem(QString::number(i)));
        FileTree tree(&model,&surface);tree.setGeometry(0,0,480,360);QWidget footer;footer.resize(480,40);
        FileViewportFade::bindFooter(&footer,&tree);surface.show();QVERIFY(QTest::qWaitForWindowExposed(&surface));
        auto *bar=tree.verticalScrollBar();QTRY_VERIFY(bar->maximum()>2);bar->setValue(bar->maximum()/2);QCoreApplication::processEvents();
        for(const auto name:{"fileViewportFadeTop","fileViewportFadeBottom"}){
            auto *band=tree.findChild<QWidget *>(name,Qt::FindDirectChildrenOnly);QVERIFY(band&&band->isVisible());
            QImage expected(band->size()*band->devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
            expected.setDevicePixelRatio(band->devicePixelRatioF());expected.fill(Qt::transparent);
            {QPainter p(&expected);Surface::paintBackground(p,band->rect(),band);}
            const auto actual=band->grab().toImage();const qreal dpr=actual.devicePixelRatio();
            const int x=qRound((band->width()-20)*dpr);
            const int row=QString::fromLatin1(name).endsWith("Top")?0:band->height()-1;
            const int y=qMin(actual.height()-1,qRound(row*dpr));const QColor a=actual.pixelColor(x,y),b=expected.pixelColor(x,y);
            QVERIFY(qAbs(a.red()-b.red())<5);QVERIFY(qAbs(a.green()-b.green())<5);QVERIFY(qAbs(a.blue()-b.blue())<5);
        }
    }
    Theme::setDark(previous);
}
