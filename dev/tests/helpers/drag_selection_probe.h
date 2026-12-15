#pragma once
#ifdef Q_OS_WIN
#include <shellapi.h>
namespace DragCaptureProbe {
static QStringList paths;
static int calls=0;static DWORD offered=0;
static POINT cursor{};static HWND foreground=nullptr;static HWND dragFocus=nullptr;
static BOOL WINAPI getCursor(POINT *point){*point=cursor;return TRUE;}
static HWND WINAPI getForeground(){return foreground;}
static HWND WINAPI getFocus(){return dragFocus;}
static HRESULT WINAPI capture(IDataObject *data,IDropSource *,DWORD actions,DWORD *effect){
    ++calls;offered=actions;FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};
    if(data->GetData(&format,&medium)==S_OK){const auto count=DragQueryFileW((HDROP)medium.hGlobal,0xffffffff,nullptr,0);for(UINT i=0;i<count;++i){wchar_t path[32768]{};DragQueryFileW((HDROP)medium.hGlobal,i,path,32768);paths.append(QDir::fromNativeSeparators(QString::fromWCharArray(path)));}ReleaseStgMedium(&medium);}
    if(effect)*effect=DROPEFFECT_NONE;return DRAGDROP_S_CANCEL;
}
struct Hook {ULONG_PTR *slot=nullptr;ULONG_PTR previous=0;
    bool install(HMODULE module,const char *library,const char *function,ULONG_PTR replacement){if(!module)return false;auto base=reinterpret_cast<unsigned char *>(module);auto dos=reinterpret_cast<IMAGE_DOS_HEADER *>(base);auto nt=reinterpret_cast<IMAGE_NT_HEADERS *>(base+dos->e_lfanew);auto desc=reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base+nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
      for(;desc->Name;++desc){if(_stricmp(reinterpret_cast<char *>(base+desc->Name),library))continue;auto names=reinterpret_cast<IMAGE_THUNK_DATA *>(base+desc->OriginalFirstThunk);auto values=reinterpret_cast<IMAGE_THUNK_DATA *>(base+desc->FirstThunk);for(;names->u1.AddressOfData;++names,++values){if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))continue;auto name=reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(base+names->u1.AddressOfData);if(strcmp(reinterpret_cast<char *>(name->Name),function))continue;slot=&values->u1.Function;DWORD old=0;if(!VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&old)){slot=nullptr;return false;}previous=*slot;*slot=replacement;DWORD ignored;VirtualProtect(slot,sizeof(*slot),old,&ignored);return true;}}return false;}
    ~Hook(){if(slot){DWORD old=0;if(VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&old)){*slot=previous;DWORD ignored;VirtualProtect(slot,sizeof(*slot),old,&ignored);}}}
};
}
#endif
namespace DragSelectionProbe { inline void run(){
#ifndef Q_OS_WIN
        QSKIP("Windows drag data contract");
#else
        QTemporaryDir files;for(const auto &name:{QStringLiteral("one.txt"),QStringLiteral("two.txt")}){QFile file(files.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));}
        qInfo("drag-selection: create browser");FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());qInfo("drag-selection: initial restoration settled");
        DragCaptureProbe::Hook hook,cursorHook,foregroundHook,focusHook;auto platform=GetModuleHandleW(L"qwindows.dll");QVERIFY(hook.install(platform,"ole32.dll","DoDragDrop",reinterpret_cast<ULONG_PTR>(&DragCaptureProbe::capture)));QVERIFY(cursorHook.install(platform,"user32.dll","GetCursorPos",reinterpret_cast<ULONG_PTR>(&DragCaptureProbe::getCursor)));QVERIFY(foregroundHook.install(GetModuleHandleW(nullptr),"user32.dll","GetForegroundWindow",reinterpret_cast<ULONG_PTR>(&DragCaptureProbe::getForeground)));QVERIFY(focusHook.install(platform,"user32.dll","GetFocus",reinterpret_cast<ULONG_PTR>(&DragCaptureProbe::getFocus)));QWidget peer;peer.show();DragCaptureProbe::foreground=reinterpret_cast<HWND>(peer.winId());
        qInfo("drag-selection: hook installed");for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            qInfo("drag-selection: mode %d",int(mode));browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());qInfo("drag-selection: mode settled");auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
            auto *selection=view->selectionModel();selection->clearSelection();for(int row=0;row<2;++row)selection->select(view->model()->index(row,0,view->rootIndex()),QItemSelectionModel::Select|QItemSelectionModel::Rows);
            QCOMPARE(selection->selectedRows(0).size(),2);const auto index=view->model()->index(0,0,view->rootIndex());const auto point=view->visualRect(index).center();const auto global=view->viewport()->mapToGlobal(point);auto *window=browser.window()->windowHandle();QVERIFY(window);
            const auto handle=reinterpret_cast<HWND>(window->winId());DragCaptureProbe::dragFocus=handle;const auto nativePoint=QHighDpi::toNativePixels(global,window);DragCaptureProbe::cursor={nativePoint.x(),nativePoint.y()};qInfo()<<"drag-selection hit"<<global<<QCursor::pos()<<point<<view->indexAt(point)<<browser.childAt(browser.mapFromGlobal(QCursor::pos()))<<"dpr"<<window->devicePixelRatio()<<"hwnd"<<handle<<"foreground"<<DragCaptureProbe::foreground;QCOMPARE(SendMessageW(handle,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(handle),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));qInfo("drag-selection: inactive guard accepted");qInfo("drag-selection: sending press");QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(window,window->mapFromGlobal(global),global,Qt::LeftButton,Qt::LeftButton,QEvent::MouseButtonPress);
            qInfo("drag-selection: press delivered");const auto release=qScopeGuard([window,global]{QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(window,window->mapFromGlobal(global),global,Qt::NoButton,Qt::LeftButton,QEvent::MouseButtonRelease);});QCOMPARE(QApplication::mouseButtons(),Qt::MouseButtons(Qt::LeftButton));DragCaptureProbe::paths.clear();DragCaptureProbe::calls=0;PostMessageW(handle,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(10,10));qInfo("drag-selection: invoking drag");FileDelegate::startDrag(view,Qt::CopyAction|Qt::MoveAction);qInfo("drag-selection: drag returned %d",DragCaptureProbe::calls);
            QCOMPARE(DragCaptureProbe::calls,1);QVERIFY(DragCaptureProbe::offered&DROPEFFECT_COPY);QVERIFY(DragCaptureProbe::offered&DROPEFFECT_MOVE);QVERIFY(DragCaptureProbe::offered&DROPEFFECT_LINK);QCOMPARE(DragCaptureProbe::paths.size(),2);QVERIFY(DragCaptureProbe::paths.contains(files.filePath("one.txt")));QVERIFY(DragCaptureProbe::paths.contains(files.filePath("two.txt")));

        }
        qInfo("drag-selection: archive source");
        FileArchive::Request request;request.operation=FileArchive::Operation::CreateZip;request.sources={files.filePath("one.txt")};request.destination=files.filePath("sample.zip");QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        QWidget host;host.resize(900,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,request.destination);
        QWidget *page=nullptr;for(auto *top:QApplication::topLevelWidgets())if(auto *found=top->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *archive=page->findChild<FileBrowser *>();QVERIFY(archive);auto *view=archive->activeView();QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount()>0,15000);archive->selectIds({"one.txt"});QTRY_COMPARE(view->selectionModel()->selectedRows(0).size(),1);
        auto *archiveModel=view->model();while(auto *proxy=qobject_cast<QAbstractProxyModel *>(archiveModel))archiveModel=proxy->sourceModel();auto *provider=dynamic_cast<FileDragSource *>(archiveModel);QVERIFY(provider);bool warmed=false;QMimeData *warmData=nullptr;provider->prepareDragData({"one.txt"},[&](QMimeData *data){warmData=data;warmed=true;});QTRY_VERIFY_WITH_TIMEOUT(warmed,15000);QVERIFY(warmData);std::unique_ptr<QMimeData> warmOwner(warmData);auto *archiveWindow=view->window()->windowHandle();QVERIFY(archiveWindow);const auto archiveHandle=reinterpret_cast<HWND>(archiveWindow->winId());DragCaptureProbe::dragFocus=archiveHandle;const auto selected=view->selectionModel()->selectedRows(0).first();const auto archiveGlobal=view->viewport()->mapToGlobal(view->visualRect(selected).center());
        QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(archiveWindow,archiveWindow->mapFromGlobal(archiveGlobal),archiveGlobal,Qt::LeftButton,Qt::LeftButton,QEvent::MouseButtonPress);
        const auto archiveRelease=qScopeGuard([archiveWindow,archiveGlobal]{QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(archiveWindow,archiveWindow->mapFromGlobal(archiveGlobal),archiveGlobal,Qt::NoButton,Qt::LeftButton,QEvent::MouseButtonRelease);});
        QCOMPARE(QApplication::mouseButtons(),Qt::MouseButtons(Qt::LeftButton));DragCaptureProbe::calls=0;DragCaptureProbe::offered=0;QTimer messages;QObject::connect(&messages,&QTimer::timeout,[archiveHandle]{PostMessageW(archiveHandle,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(10,10));});messages.start(20);
        PostMessageW(archiveHandle,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(10,10));FileDelegate::startDrag(view,Qt::CopyAction|Qt::MoveAction|Qt::LinkAction);QTRY_COMPARE_WITH_TIMEOUT(DragCaptureProbe::calls,1,15000);messages.stop();QCOMPARE(DragCaptureProbe::offered,DWORD(DROPEFFECT_COPY));
#endif
    }

}
