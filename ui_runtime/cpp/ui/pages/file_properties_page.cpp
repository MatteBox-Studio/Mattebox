#include "file_properties_page.h"
#include "file_property_capabilities.h"
#include "runtime/file_types.h"
#include "../controls/selectable_label.h"
#include "../controls/app_dialog.h"
#include "../controls/action_button.h"
#include "../controls/text_input.h"
#include "../controls/app_toast.h"
#include "../controls/check_box.h"
#include "../controls/option_select.h"
#include "runtime/file_shell_commands.h"
#include "files_page.h"
#include "../theme/theme.h"
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLocale>
#include <QFileInfo>
#include <QDir>
#include <QAction>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
QString shortcutCommand(const QString &target,const QString &arguments){
  if(target.isEmpty())return {};
  const bool quote=target.contains(' ')||target.contains('\t');
  return (quote?'"'+target+'"':target)+(arguments.isEmpty()?QString():' '+arguments);
}
bool splitShortcutCommand(const QString &command,QString &target,QString &arguments){
  const auto input=command.trimmed();if(input.isEmpty()){target.clear();arguments.clear();return true;}
  qsizetype end=0;
  if(input.startsWith('"')){end=input.indexOf('"',1);if(end<0)return false;target=input.mid(1,end-1);++end;if(end<input.size()&&!input[end].isSpace())return false;}
  else {while(end<input.size()&&!input[end].isSpace())++end;target=input.left(end);}
  if(target.contains('"'))return false;
  while(end<input.size()&&input[end].isSpace())++end;arguments=input.mid(end);return true;
}
QString sizeText(quint64 bytes){
  static const char *units[]{"B","KiB","MiB","GiB","TiB","PiB","EiB"};
  double value=double(bytes);int unit=0;while(value>=1024.&&unit<6){value/=1024.;++unit;}
  const auto locale=QLocale();
  return locale.toString(value,'f',unit?1:0)+' '+units[unit]+" ("+locale.toString(qulonglong(bytes))+' '+text(u"\u5b57\u8282")+')';
}
}
FilePropertiesPage::FilePropertiesPage(QWidget *parent):QWidget(parent),m_statistics(new FileStatistics(this)){
  setObjectName("filePropertiesPage");setProperty("scaleManaged",true);
  auto *layout=new QFormLayout(this);layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  layout->setLabelAlignment(Qt::AlignRight|Qt::AlignVCenter);
  layout->setFormAlignment(Qt::AlignTop);
  const auto row=[&](const char16_t *caption,const char *name){
    auto *label=new SelectableLabel(this);label->setObjectName(name);label->setWordWrap(true);
    auto *title=new SelectableLabel(text(caption),this);layout->addRow(title,label);
    const bool visible=FilePropertyCapabilities::visible(QString::fromLatin1(name));
    label->setVisible(visible);title->setVisible(visible);return label;
  };
  m_name=row(u"\u540d\u79f0","propertiesName");m_name->setWordWrap(false);m_name->setMinimumWidth(0);m_name->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
  m_files=row(u"\u6587\u4ef6\u6570","propertiesFiles");m_folders=row(u"\u6587\u4ef6\u5939\u6570","propertiesFolders");
  m_size=row(u"\u5927\u5c0f","propertiesSize");m_allocated=row(u"\u5360\u7528\u7a7a\u95f4","propertiesAllocated");
  m_dimensions=row(u"\u50cf\u7d20\u5c3a\u5bf8","propertiesDimensions");m_dimensions->setWordWrap(false);
  m_dimensions->hide();layout->labelForField(m_dimensions)->hide();
  connect(m_statistics,&FileStatistics::imageClassification,this,[this,layout](bool known,bool images){
    m_showDimensions=FilePropertyCapabilities::visible(u"propertiesDimensions",known&&images);m_dimensions->setText(m_showDimensions?QString("..."):QString());
    m_dimensions->setVisible(m_showDimensions);layout->labelForField(m_dimensions)->setVisible(m_showDimensions);
  });
  const auto metrics=[this,layout]{layout->setContentsMargins(0,0,0,0);layout->setVerticalSpacing(Theme::dp(Theme::controlSpacing));
    layout->setHorizontalSpacing(Theme::dp(Theme::controlSpacing*2));
    for(auto *label:findChildren<SelectableLabel *>())label->setFont(Theme::font(Theme::dialogBodyFontPixels()));updateSelectionName();};
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();
  connect(m_statistics,&FileStatistics::changed,this,[this,layout](const FileStatisticsResult &value){
    m_files->setText(QLocale().toString(qulonglong(value.files)));m_folders->setText(QLocale().toString(qulonglong(value.folders)));
    m_size->setText(sizeText(value.bytes));m_allocated->setText(sizeText(value.allocated));
    for(auto *label:{m_files,m_folders,m_size,m_allocated})label->setToolTip(value.errorDetails.join('\n'));
    if(m_showDimensions){
      QString dimensions="...";
      if(value.complete){
        if(value.unknownImageSizes)dimensions=text(u"\u90e8\u5206\u5c3a\u5bf8\u65e0\u6cd5\u8bfb\u53d6");
        else if(value.mixedImageSizes)dimensions=text(u"\u5c3a\u5bf8\u4e0d\u4e00\u81f4");
        else if(value.imageSize.isValid())dimensions=QString::number(value.imageSize.width())+" x "+QString::number(value.imageSize.height());
        else dimensions=text(u"\u65e0\u6cd5\u8bfb\u53d6\u5c3a\u5bf8");
      }
      m_dimensions->setText(dimensions);
    }
    setProperty("statisticsComplete",value.complete);setProperty("statisticsErrors",qulonglong(value.errors));
  });
}
void FilePropertiesPage::open(QWidget *host,const QStringList &paths,bool confirmedImageFiles){
  if(paths.isEmpty())return;
  auto *page=new FilePropertiesPage;page->setPaths(paths,confirmedImageFiles);
  auto *dialog=AppDialog::content(host,text(u"\u5c5e\u6027"),page);if(!dialog){delete page;return;}page->m_dialog=dialog;
  auto *systemAction=new QAction(text(u"\u7cfb\u7edf\u5c5e\u6027"),dialog);
  auto *systemButton=new ActionButton(systemAction,{},0,nullptr,ActionButton::Appearance::Outline);
  systemButton->setObjectName("propertiesSystemButton");dialog->insertFooterLeadingWidget(systemButton);
  connect(systemAction,&QAction::triggered,page,[page,paths]{
    FileShellCommands::showSystemProperties(paths,page,[owner=QPointer<FilePropertiesPage>(page)](bool ok){
      if(owner&&!ok)AppToast::show(owner,text(u"\u65e0\u6cd5\u6253\u5f00\u7cfb\u7edf\u5c5e\u6027"),AppToast::Level::Error);
    });
  });
  if(!page->m_shortcutPath.isEmpty()){
    auto *action=new QAction(text(u"\u6253\u5f00\u6587\u4ef6\u6240\u5728\u4f4d\u7f6e"),dialog);page->m_openLocation=action;action->setEnabled(false);
    auto *button=new ActionButton(action,{},0,nullptr,ActionButton::Appearance::Outline);button->setObjectName("propertiesOpenTargetLocation");dialog->insertFooterWidget(button);
    connect(action,&QAction::triggered,page,[page,owner=QPointer<QWidget>(host)]{if(owner)page->openShortcutLocation(owner);});
    if(page->m_shortcutLoading)dialog->setPending(true);
  }
  dialog->setAsyncCommit([page](std::function<void(bool)> complete){
    if(!page->m_shortcutPath.isEmpty())page->commitShortcut(std::move(complete));else page->commitShare(std::move(complete));
  });
#ifdef Q_OS_WIN
  if(paths.size()==1&&page->m_shortcutPath.isEmpty())page->prepareShare(paths.first());
#endif
}
void FilePropertiesPage::setPaths(const QStringList &paths,bool confirmedImageFiles){
  if(m_shareRequest)m_shareRequest->store(true);++m_shareGeneration;m_sharePath.clear();m_shareOriginal.clear();if(m_shareControls)m_shareControls->hide();
  if(m_shortcutRequest)m_shortcutRequest->store(true);++m_shortcutGeneration;m_shortcutPath.clear();m_shortcutOriginal.clear();m_shortcutLoading=false;
  if(m_shortcutTarget){auto *form=static_cast<QFormLayout *>(layout());for(auto *field:{m_shortcutTarget,m_shortcutWorking})form->setRowVisible(field,false);}
  QStringList names;for(int i=0;i<paths.size()&&i<3;++i){const auto file=QFileInfo(paths[i]);names.append(file.fileName().isEmpty()?QDir::toNativeSeparators(file.absoluteFilePath()):file.fileName());}
  m_selectionName=names.join(text(u"\u3001"));
  if(paths.size()>3)m_selectionName+=text(u"\u2026\uff08\u5171 %1 \u9879\uff09").arg(paths.size());
  m_name->setToolTip(m_selectionName);m_name->setProperty("selectionName",m_selectionName);updateSelectionName();
  m_showDimensions=FilePropertyCapabilities::visible(u"propertiesDimensions",confirmedImageFiles);
  m_dimensions->setText(m_showDimensions?QString("..."):QString());m_dimensions->setVisible(m_showDimensions);
  static_cast<QFormLayout *>(layout())->labelForField(m_dimensions)->setVisible(m_showDimensions);
  setProperty("statisticsComplete",false);
  for(auto *label:{m_files,m_folders,m_size,m_allocated})label->setText("...");
  m_statistics->start(paths);
#ifdef Q_OS_WIN
  if(paths.size()==1&&QFileInfo(paths.first()).suffix().compare("lnk",Qt::CaseInsensitive)==0)prepareShortcut(paths.first());
#endif
}
void FilePropertiesPage::prepareShortcut(const QString &path){
  if(!m_shortcutTarget){
    auto *form=static_cast<QFormLayout *>(layout());
    const auto field=[this,form](const char16_t *caption,const char *name){auto *input=new TextInput(this);input->setObjectName(name);input->setEnabled(false);
      form->addRow(new SelectableLabel(text(caption),this),input);return input;};
    m_shortcutTarget=field(u"\u76ee\u6807","propertiesShortcutTarget");m_shortcutWorking=field(u"\u8d77\u59cb\u4f4d\u7f6e","propertiesShortcutWorking");
  }
  auto *form=static_cast<QFormLayout *>(layout());for(auto *field:{m_shortcutTarget,m_shortcutWorking}){form->setRowVisible(field,true);field->clear();field->setEnabled(false);}
  m_shortcutPath=path;m_shortcutLoading=true;const auto generation=++m_shortcutGeneration;
  m_shortcutRequest=FileShellCommands::shortcutProperties(path,{},this,[this,generation](QVariantMap result){
    if(generation!=m_shortcutGeneration)return;m_shortcutRequest.reset();m_shortcutLoading=false;
    if(result.value("ok").toBool()){
      m_shortcutOriginal=result;m_shortcutTarget->setText(shortcutCommand(result.value("target").toString(),result.value("arguments").toString()));m_shortcutWorking->setText(result.value("working").toString());
      for(auto *field:{m_shortcutTarget,m_shortcutWorking})field->setEnabled(true);
      if(m_openLocation)m_openLocation->setEnabled(true);
    }else AppToast::show(this,text(u"\u65e0\u6cd5\u8bfb\u53d6\u5feb\u6377\u65b9\u5f0f\u4fe1\u606f"),AppToast::Level::Error);
    if(m_dialog)m_dialog->setPending(false);
  });
}
void FilePropertiesPage::commitShortcut(std::function<void(bool)> complete){
  if(m_shortcutOriginal.isEmpty()){complete(true);return;}
  QString target,arguments;
  if(!splitShortcutCommand(m_shortcutTarget->text(),target,arguments)){AppToast::show(this,text(u"\u65e0\u6cd5\u4fdd\u5b58\u5feb\u6377\u65b9\u5f0f\u4fe1\u606f"),AppToast::Level::Error);complete(false);return;}
  if(target.isEmpty()&&m_shortcutOriginal.value("target").toString().isEmpty())arguments=m_shortcutOriginal.value("arguments").toString();
  QVariantMap change{{"target",target},{"working",m_shortcutWorking->text()},{"arguments",arguments},{"proof",m_shortcutOriginal.value("proof")}};
  if(change.value("target")==m_shortcutOriginal.value("target")&&change.value("working")==m_shortcutOriginal.value("working")&&change.value("arguments")==m_shortcutOriginal.value("arguments")){complete(true);return;}
  for(auto *field:{m_shortcutTarget,m_shortcutWorking})field->setEnabled(false);if(m_openLocation)m_openLocation->setEnabled(false);
  const auto generation=++m_shortcutGeneration;
  m_shortcutRequest=FileShellCommands::shortcutProperties(m_shortcutPath,change,this,[this,generation,complete=std::move(complete)](QVariantMap result){
    if(generation!=m_shortcutGeneration)return;m_shortcutRequest.reset();const bool okay=result.value("ok").toBool();
    if(!okay){for(auto *field:{m_shortcutTarget,m_shortcutWorking})field->setEnabled(true);if(m_openLocation)m_openLocation->setEnabled(true);
      const bool changed=result.value("stage").toString()=="shortcut-changed";
      AppToast::show(this,changed?text(u"\u5feb\u6377\u65b9\u5f0f\u5df2\u88ab\u5176\u4ed6\u7a0b\u5e8f\u4fee\u6539\uff0c\u8bf7\u91cd\u65b0\u6253\u5f00\u5c5e\u6027"):
          text(u"\u65e0\u6cd5\u4fdd\u5b58\u5feb\u6377\u65b9\u5f0f\u4fe1\u606f"),AppToast::Level::Error);}
    complete(okay);
  });
}
void FilePropertiesPage::openShortcutLocation(QWidget *host){
  if(!host||m_shortcutOriginal.isEmpty())return;QString target,arguments;
  if(!splitShortcutCommand(m_shortcutTarget->text(),target,arguments))target.clear();
  if(target.isEmpty()){AppToast::show(host,text(u"\u65e0\u6cd5\u627e\u5230\u5feb\u6377\u65b9\u5f0f\u76ee\u6807"),AppToast::Level::Error);return;}
#ifdef Q_OS_WIN
  wchar_t expanded[32768]{};const DWORD count=ExpandEnvironmentStringsW(reinterpret_cast<LPCWSTR>(target.utf16()),expanded,32768);
  if(count&&count<=32768)target=QString::fromWCharArray(expanded);
#endif
  if(QDir::isRelativePath(target))target=QDir(m_shortcutWorking->text()).absoluteFilePath(target);target=QDir::cleanPath(target);
  const QPointer<QWidget> owner=host;
  FileShellCommands::inspectEntry(target,this,[owner,target](QVariantMap receipt){
    if(!owner)return;if(!receipt.value("exists").toBool()){AppToast::show(owner,text(u"\u65e0\u6cd5\u627e\u5230\u5feb\u6377\u65b9\u5f0f\u76ee\u6807"),AppToast::Level::Error);return;}
    FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=QFileInfo(target).absolutePath();state.selection={target};FilesPage::openDirectory(owner,state);
  });
}
void FilePropertiesPage::prepareShare(const QString &path){
  m_sharePath=path;const auto generation=++m_shareGeneration;
  m_shareRequest=FileShellCommands::shareProperties(path,{},this,[this,generation](QVariantMap result){
    if(generation!=m_shareGeneration||!m_dialog)return;m_shareRequest.reset();
    if(!result.value("ok").toBool()&&result.value("stage").toString()=="share-not-folder")return;
    if(!result.value("ok").toBool())qWarning("share-inspection-failed stage=%s code=%s",qPrintable(result.value("stage").toString()),qPrintable(result.value("code").toString()));
    auto *controls=new QWidget(m_dialog);controls->setObjectName("propertiesShareControls");auto *layout=new QHBoxLayout(controls);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(Theme::dp(Theme::controlSpacing));
    m_shareEnabled=new CheckBox(text(u"\u5171\u4eab"),controls);m_shareEnabled->setObjectName("propertiesShareEnabled");layout->addWidget(m_shareEnabled);
    m_sharePermission=new OptionSelect(controls);m_sharePermission->setObjectName("propertiesSharePermission");
    m_sharePermission->addItem(text(u"\u4ec5\u8bfb\u53d6"),"read");m_sharePermission->addItem(text(u"\u5b8c\u5168\u63a7\u5236"),"full");
    m_sharePermission->setPlaceholderText(text(u"\u9009\u62e9\u6743\u9650"));layout->addWidget(m_sharePermission);m_shareControls=controls;
    m_shareOriginal=result;const bool valid=result.value("ok").toBool()&&result.value("editable").toBool();
    m_shareEnabled->setChecked(result.value("shared").toBool());m_shareEnabled->setEnabled(valid);m_sharePermission->setEnabled(valid);
    m_sharePermission->setCurrentIndex(m_sharePermission->findData(result.value("permission","read").toString()));
    m_sharePermission->setVisible(valid&&m_shareEnabled->isChecked());
    connect(m_shareEnabled,&QCheckBox::toggled,controls,[this](bool enabled){if(m_sharePermission)m_sharePermission->setVisible(enabled);if(m_dialog)m_dialog->updateGeometry();});
    if(!valid){m_shareEnabled->setText(text(u"\u5171\u4eab\uff08\u4e0d\u53ef\u7528\uff09"));const auto reason=result.value("multiple").toBool()?text(u"\u6b64\u6587\u4ef6\u5939\u6709\u591a\u4e2a\u5171\u4eab\uff0c\u8bf7\u4f7f\u7528\u7cfb\u7edf\u5c5e\u6027\u7ba1\u7406"):
        text(u"\u65e0\u6cd5\u8bfb\u53d6\u7cfb\u7edf\u5171\u4eab\u72b6\u6001");controls->setToolTip(reason);m_shareEnabled->setToolTip(reason);}
    m_dialog->insertFooterWidget(controls);
  });
}
void FilePropertiesPage::commitShare(std::function<void(bool)> complete){
  if(m_shareOriginal.isEmpty()||!m_shareOriginal.value("ok").toBool()||!m_shareOriginal.value("editable").toBool()||!m_shareEnabled||!m_sharePermission){complete(true);return;}
  const bool enabled=m_shareEnabled->isChecked();const auto permission=m_sharePermission->currentData().toString();
  if(enabled&&permission.isEmpty()&&m_shareOriginal.value("shared").toBool()&&m_shareOriginal.value("permission").toString()=="custom"){complete(true);return;}
  if(enabled==m_shareOriginal.value("shared").toBool()&&(!enabled||permission==m_shareOriginal.value("permission").toString())){complete(true);return;}
  if(enabled&&permission.isEmpty()){AppToast::show(this,text(u"\u8bf7\u9009\u62e9\u5171\u4eab\u6743\u9650"),AppToast::Level::Error);complete(false);return;}
  m_shareControls->setEnabled(false);
  const auto submit=[this,enabled,permission,complete](bool startServer){
    const auto generation=++m_shareGeneration;
    QVariantMap change{{"shared",enabled},{"permission",permission},{"proof",m_shareOriginal.value("proof")},{"startServer",startServer}};
    m_shareRequest=FileShellCommands::shareProperties(m_sharePath,change,this,[this,generation,complete](QVariantMap result){
      if(generation!=m_shareGeneration)return;m_shareRequest.reset();const bool okay=result.value("ok").toBool();
      if(!okay){qWarning("share-update-failed stage=%s code=%s",qPrintable(result.value("stage").toString()),qPrintable(result.value("code").toString()));if(m_shareControls)m_shareControls->setEnabled(true);AppToast::show(this,text(u"\u65e0\u6cd5\u4fee\u6539\u5171\u4eab\u8bbe\u7f6e"),AppToast::Level::Error);}
      complete(okay);
    });
  };
  if(!m_shareOriginal.value("serverStartRequired").toBool()){submit(false);return;}
  const auto accepted=std::make_shared<bool>(false);const QPointer<FilePropertiesPage> owner=this;
  auto *dialog=AppDialog::confirm(m_dialog,text(u"\u5171\u4eab"),
      text(u"\u542f\u7528\u5171\u4eab\u9700\u8981\u542f\u7528\u5e76\u542f\u52a8 Windows Server \u670d\u52a1\uff0c\u5e76\u8bbe\u4e3a\u81ea\u52a8\u542f\u52a8\u3002\u662f\u5426\u7ee7\u7eed\uff1f"),
      [accepted,owner,submit]{*accepted=true;if(owner)submit(true);});
  if(!dialog){m_shareControls->setEnabled(true);complete(false);return;}
  connect(dialog,&QObject::destroyed,this,[accepted,owner,complete]{if(!*accepted&&owner){if(owner->m_shareControls)owner->m_shareControls->setEnabled(true);complete(false);}});
}
void FilePropertiesPage::updateSelectionName(){m_name->setText(m_name->fontMetrics().elidedText(m_selectionName,Qt::ElideMiddle,qMax(0,m_name->width())));}
void FilePropertiesPage::resizeEvent(QResizeEvent *event){QWidget::resizeEvent(event);if(layout())layout()->activate();updateSelectionName();}
