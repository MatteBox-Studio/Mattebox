#pragma once

template<class Mouse>
void verifySelectionBandRetiresAtDragHandoff(QAbstractItemView *view,QPoint start,QPoint end,Mouse mouse){
    mouse(view,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
    mouse(view,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
    auto *viewport=view->viewport();
    QVERIFY(viewport->findChild<QWidget *>("sharedSelectionBand"));
    FileDragSource::runNativeDrag(view,[&]{
        QVERIFY(!viewport->findChild<QWidget *>("sharedSelectionBand"));
        mouse(view,QEvent::MouseMove,start,Qt::NoButton,Qt::LeftButton);
        QVERIFY(!viewport->findChild<QWidget *>("sharedSelectionBand"));
    });
    mouse(view,QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
}

inline void verifyTreeInwardDrop(FileTree *tree,const QModelIndex &inner,
                                const QMimeData &mime,const QString &destination){
    auto *viewport=tree->viewport();
    const QPoint point(tree->isRightToLeft()?4:viewport->width()-5,tree->visualRect(inner).center().y());
    QVERIFY(!tree->indexAt(point).isValid());
    QDragEnterEvent enter(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);
    QApplication::sendEvent(viewport,&enter);
    QDragMoveEvent move(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);
    QApplication::sendEvent(viewport,&move);QVERIFY(move.isAccepted());
    auto expected=tree->visualRect(inner);
    for(auto row=tree->indexBelow(inner);row.isValid()&&row.parent()==inner;row=tree->indexBelow(row))
        expected.setBottom(tree->visualRect(row).bottom());
    expected.setLeft(0);expected.setWidth(viewport->width());
    QCOMPARE(SelectionBand::dropTargetRect(tree),expected);
    QDropEvent drop(QPointF(point),Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);
    QApplication::sendEvent(viewport,&drop);QVERIFY(drop.isAccepted());
    QTRY_VERIFY(QFileInfo::exists(destination));
}
