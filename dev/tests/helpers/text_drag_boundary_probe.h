#pragma once
#include "ui/controls/wrapped_text_input.h"
#include "ui/controls/selectable_label.h"
#include <QMouseEvent>
#include <QTextCursor>

inline void verifyFirstTextDragOutsideFollowsHorizontalPosition(){
    const QString text="abcdefghij";
    for(int kind=0;kind<3;++kind){
        QWidget host;host.resize(400,260);
        auto *other=new QLineEdit(&host);other->setGeometry(10,10,150,30);other->setText("other");
        QWidget *owner=nullptr,*target=nullptr;
        TextInput *line=nullptr;WrappedTextInput *multi=nullptr;SelectableLabel *label=nullptr;
        if(kind==0){line=new TextInput(&host);line->setText(text);owner=target=line;}
        else if(kind==1){multi=new WrappedTextInput(&host);multi->setPlainText(text);owner=multi;target=multi->viewport();}
        else {label=new SelectableLabel(text,&host,false,true);label->setAlignment(Qt::AlignLeft|Qt::AlignTop);owner=target=label;}
        owner->setGeometry(10,60,260,80);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        other->setFocus();QTRY_VERIFY(other->hasFocus());
        int startX=0,nextX=0,y=0;
        if(line){
            y=line->height()/2;
            for(int x=0;x<line->width();++x){const int index=line->cursorPositionAt(QPoint(x,y));if(index==3&&!startX)startX=x;if(index==7&&!nextX)nextX=x;}
        }else if(multi){
            QTextCursor cursor(multi->document());cursor.setPosition(3);auto first=multi->cursorRect(cursor);
            cursor.setPosition(7);auto second=multi->cursorRect(cursor);startX=first.center().x();nextX=second.center().x();y=first.center().y();
        }else{
            startX=label->fontMetrics().horizontalAdvance(text.first(3));nextX=label->fontMetrics().horizontalAdvance(text.first(7));
            y=label->fontMetrics().height()/2;
        }
        QVERIFY(nextX>startX);const QPoint start(startX,y),same(startX,target->height()+20),next(nextX,target->height()+20);
        const auto selected=[&]()->QString{return line?line->selectedText():multi?multi->textCursor().selectedText():label->selectedText();};
        QString firstResult;
        for(int attempt=0;attempt<2;++attempt){
            if(attempt)QTest::mouseClick(target,Qt::LeftButton,Qt::NoModifier,start);
            QTest::mousePress(target,Qt::LeftButton,Qt::NoModifier,start);
            QMouseEvent sameMove(QEvent::MouseMove,same,target->mapToGlobal(same),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(target,&sameMove);
            QVERIFY2(selected().size()<=1,qPrintable(QString("kind %1 attempt %2 selected %3").arg(kind).arg(attempt).arg(selected())));
            QMouseEvent nextMove(QEvent::MouseMove,next,target->mapToGlobal(next),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(target,&nextMove);
            const auto result=selected();QVERIFY(!result.isEmpty());QVERIFY(result.size()<text.size());
            if(attempt==0)firstResult=result;else QCOMPARE(result,firstResult);
            QTest::mouseRelease(target,Qt::LeftButton,Qt::NoModifier,next);
        }
    }
}
