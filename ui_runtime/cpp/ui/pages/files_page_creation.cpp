#include "files_page.h"
#include "../controls/app_menu.h"
#include "../controls/app_dialog.h"
#include "../controls/app_toast.h"
#include "../theme/localized_text.h"
#include "../theme/icons.h"
#include "runtime/file_operations.h"
#include "../models/local_files.h"
#include <QDir>
#include <QFileInfo>
#include <QPointer>

void FilesPage::addCreationMenu(AppMenu *menu,const QString &directory,bool siblings){
    auto *create=menu->addSubMenu(QString::fromUtf16(siblings?u"\u65b0\u5efa\u5230\u540c\u7ea7":u"\u65b0\u5efa"));
    create->menuAction()->setIcon(Icons::glyph("plus"));
    create->menuAction()->setObjectName("createCommands");
    create->menuAction()->setProperty("glyph","plus");menu->presentCommand(create->menuAction());
    create->setObjectName("fileNewMenu");create->menuAction()->setEnabled(!directory.isEmpty());
    if(siblings){menu->setToolTipsVisible(true);create->menuAction()->setToolTip(QString::fromUtf16(u"\u521b\u5efa\u5230\uff1a")+QDir::toNativeSeparators(directory));}
    for(const auto &type:FileOperations::instance()->creationTypes()){
        auto *command=create->addAction(type.label);command->setObjectName("createType-"+type.id);
        command->setIcon(Icons::glyph(type.folder?"folder-artwork":"file-artwork"));
        command->setProperty("glyph",type.folder?"folder-artwork":"file-artwork");create->presentCommand(command);
        connect(command,&QAction::triggered,this,[this,type,directory]{createLocal(type,directory);});
    }
}
void FilesPage::createLocal(const FileCreation::Type &type,const QString &directory){
    const QPointer<FilesPage> page(this);
    AppDialog::input(this,QString::fromUtf16(u"\u65b0\u5efa")+type.label,UiText::text("Name"),[page,type,directory](QString name){
        if(!page)return;
        if(!type.folder&&!type.suffix.isEmpty()&&!name.endsWith(type.suffix,Qt::CaseInsensitive))name+=type.suffix;
        if(auto *files=page->m_browser->localFiles())files->createEntry(type,directory,name);
    });
}
