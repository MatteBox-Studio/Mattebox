#pragma once
#include <QInputMethodEvent>

template<typename Click,typename FindEditor,typename SetEditorText>
void verifySecondClickRenameInAllViews(Click click,FindEditor findEditor,SetEditorText setEditorText){
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1200,750);browser.show();
      QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *view=browser.activeView();
      const auto index=view->model()->index(0,FileModel::Name);const auto cell=view->visualRect(index);
      const auto metrics=FileDelegate::tileMetrics(view->property("fileZoom").toInt());
      const QPoint point=mode==FileBrowser::Mode::Tiles?QPoint(cell.center().x(),cell.top()+metrics.artwork+metrics.padding+metrics.gap+5):QPoint(cell.left()+Theme::dp(90),cell.center().y());
      click(view->viewport(),point);QTest::qWait(QApplication::doubleClickInterval()+30);
      click(view->viewport(),point);
      QTRY_VERIFY_WITH_TIMEOUT(findEditor(view->viewport())!=nullptr,2000);
      auto *editor=findEditor(view->viewport());
      setEditorText(editor,"Renamed-item.zip");QTest::keyClick(editor,Qt::Key_Return);
      QTRY_COMPARE(model.entry(0).name,QString("Renamed-item.zip"));
    }
}

// Exercise the shared editors through the actual file-view delegate in every mode.
template<typename FindEditor,typename SetEditorText>
void verifyRenameVerticalArrows(FindEditor findEditor,SetEditorText setEditorText){
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1200,750);browser.show();
      QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *view=browser.activeView();
      const auto index=view->model()->index(0,FileModel::Name);view->setCurrentIndex(index);view->edit(index);
      QTRY_VERIFY(findEditor(view->viewport()));auto *editor=findEditor(view->viewport());QVERIFY(editor);
      setEditorText(editor,"alpha.txt");
      if(auto *line=qobject_cast<QLineEdit *>(editor))line->setCursorPosition(3);
      else {auto *wrapped=qobject_cast<WrappedTextInput *>(editor);QVERIFY(wrapped);auto cursor=wrapped->textCursor();cursor.setPosition(3);wrapped->setTextCursor(cursor);}
      QTest::keyClick(editor,Qt::Key_Up);QVERIFY(findEditor(view->viewport())==editor);QCOMPARE(view->currentIndex(),index);
      if(auto *line=qobject_cast<QLineEdit *>(editor))QCOMPARE(line->cursorPosition(),0);
      else QCOMPARE(qobject_cast<WrappedTextInput *>(editor)->textCursor().position(),0);
      auto *wrapped=qobject_cast<WrappedTextInput *>(editor);
      const bool wraps=wrapped&&wrapped->document()->firstBlock().layout()->lineCount()>1;
      QTest::keyClick(editor,Qt::Key_Down);QVERIFY(findEditor(view->viewport())==editor);QCOMPARE(view->currentIndex(),index);
      if(auto *line=qobject_cast<QLineEdit *>(editor))QCOMPARE(line->cursorPosition(),line->text().size());
      else {
        if(wraps){QVERIFY(wrapped->textCursor().position()>0);QVERIFY(wrapped->textCursor().position()<wrapped->toPlainText().size());}
        auto cursor=wrapped->textCursor();cursor.movePosition(QTextCursor::End);cursor.movePosition(QTextCursor::PreviousCharacter);wrapped->setTextCursor(cursor);
        QTest::keyClick(editor,Qt::Key_Down);QVERIFY(findEditor(view->viewport())==editor);QCOMPARE(view->currentIndex(),index);
        QCOMPARE(wrapped->textCursor().position(),wrapped->toPlainText().size());
      }
      QInputMethodEvent preedit(QString::fromUtf16(u"\u4e2d"),{});QApplication::sendEvent(editor,&preedit);
      QVERIFY(editor->property("sharedInputComposing").toBool());
      QTest::keyClick(editor,Qt::Key_Up);QTest::keyClick(editor,Qt::Key_Down);
      QVERIFY(findEditor(view->viewport())==editor);QCOMPARE(view->currentIndex(),index);
      QVERIFY(editor->property("sharedInputComposing").toBool());
      QInputMethodEvent endComposition;QApplication::sendEvent(editor,&endComposition);
      QTest::keyClick(editor,Qt::Key_Escape);
    }
}
