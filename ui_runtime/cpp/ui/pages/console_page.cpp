#include "console_page.h"
#include "page_edge_layout.h"
#include "../controls/action_button.h"
#include "../controls/app_menu.h"
#include "../controls/app_dialog.h"
#include "../controls/app_toast.h"
#include "../controls/surface.h"
#include "../controls/task_progress.h"
#include "../controls/file_table.h"
#include "../controls/wrap_layout.h"
#include "../controls/status_badge.h"
#include "../controls/image_view.h"
#include "../controls/smooth_scroll.h"
#include "../controls/page_title.h"
#include "../models/file_model.h"
#include "../delegates/file_delegate.h"
#include "../models/local_files.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "runtime/document_preview.h"
#include "runtime/resource_monitor.h"
#include "runtime/runtime_paths.h"
#include <QAction>
#include <QAbstractProxyModel>
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QEvent>
#include <QIcon>
#include <QPixmap>
#include <QSysInfo>
#include <QStandardItemModel>
#include <QHeaderView>
#include <QLocale>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr int consoleCardVerticalInset=Surface::SettingsVerticalInset+2;
constexpr int consoleCardSpacing=Theme::controlSpacing+2;
int consoleCardOuterInset(){return qMax(0,Surface::elevationShadowInset()-Theme::dp(3));}
QString text(const char16_t *value){return QString::fromUtf16(value);}
QString bytes(quint64 value){return value?QString::number(double(value)/(1024.*1024.*1024.),'f',1)+QStringLiteral(" GB"):QStringLiteral("--");}
QLabel *label(const QString &value,QWidget *parent,bool heading=false){
    auto *result=new QLabel(value,parent);result->setWordWrap(true);
    const auto refresh=[result,heading]{result->setFont(Theme::font(heading?Theme::headingFontPixels():Theme::bodyFontPixels(),heading?QFont::DemiBold:QFont::Normal));};
    QObject::connect(Theme::notifier(),&Theme::Notifier::scaleChanged,result,refresh);refresh();return result;
}
}

ConsolePage::ConsolePage(QWidget *parent):QWidget(parent),m_monitor(ResourceMonitor::instance()){
    setObjectName("consolePage");setProperty("scaleManaged",true);
    auto *layout=new QVBoxLayout(this);layout->setAlignment(Qt::AlignTop);layout->setSizeConstraint(QLayout::SetMinimumSize);
    auto *profile=new QWidget(this);profile->setObjectName("consoleProfile");
    auto *profileRow=new QHBoxLayout(profile);
    auto *avatarAction=new QAction(this);avatarAction->setObjectName("consoleAvatarAction");
    const auto hostName=QSysInfo::machineHostName().trimmed();
    avatarAction->setProperty("avatarInitial",hostName.isEmpty()?QStringLiteral("?"):hostName.left(1).toUpper());
    m_avatar=new ActionButton(avatarAction,QStringLiteral("account"),56,profile,ActionButton::Appearance::Outline);
    m_avatar->setObjectName("consoleAvatar");m_avatar->setAvatarPresentation(true);m_avatar->setAvatarStatus(Theme::statusSuccessMarkerColor());m_avatar->setToolTip(text(u"\u672c\u673a\u8fd0\u884c\u4e2d\uff1b\u70b9\u51fb\u66f4\u6362\u5934\u50cf"));profileRow->addWidget(m_avatar);
    m_avatar->setAvatarGlowHost(this);
    auto *identity=new QVBoxLayout;identity->setAlignment(Qt::AlignVCenter);identity->setSpacing(Theme::dp(4));
    auto *name=label(QSysInfo::machineHostName().isEmpty()?text(u"\u672c\u673a\u7528\u6237"):QSysInfo::machineHostName(),profile,true);
    const auto nameFont=[name]{name->setFont(Theme::font(Theme::headingFontPixels(),QFont::DemiBold));};connect(Theme::notifier(),&Theme::Notifier::scaleChanged,name,nameFont);nameFont();
    auto *nameRow=new QHBoxLayout;nameRow->setSpacing(Theme::dp(8));nameRow->addWidget(name);
    auto *online=new StatusBadge(text(u"\u5728\u7ebf"),StatusBadge::State::Online,profile);
    online->setObjectName("consoleOnlineBadge");nameRow->addWidget(online);nameRow->addStretch();identity->addLayout(nameRow);
    auto *systemCaption=label(QSysInfo::prettyProductName(),profile);identity->addWidget(systemCaption);profileRow->addLayout(identity,1);
    layout->addWidget(profile);
    auto *cardsHost=new QWidget(this);cardsHost->setObjectName("consoleOverviewCards");
    cardsHost->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    auto *cards=new QHBoxLayout(cardsHost);layout->addWidget(cardsHost);
    const auto infoRow=[](Surface *surface,const QString &title,const QString &value){
        auto *row=new QHBoxLayout;row->setSpacing(Theme::dp(8));auto *caption=label(title,surface);auto *content=label(value,surface);
        caption->setWordWrap(false);content->setWordWrap(false);content->setAlignment(Qt::AlignRight|Qt::AlignVCenter);content->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Preferred);row->addWidget(caption);row->addStretch(1);row->addWidget(content);
        surface->contentLayout()->addLayout(row);
    };
    const auto makeCard=[this]{
        auto *card=new Surface(Surface::Kind::Settings,this);
        card->setContentVerticalInset(consoleCardVerticalInset);
        card->setContentSpacing(consoleCardSpacing);
        return card;
    };
    auto *device=makeCard();cards->addWidget(device,1);
    device->setInteractive(true);device->setPerspectiveEnabled(true);
    device->contentLayout()->setAlignment(Qt::AlignTop);
    device->contentLayout()->addWidget(label(text(u"\u8bbe\u5907\u4fe1\u606f"),device,true));
    infoRow(device,text(u"\u7cfb\u7edf"),QSysInfo::prettyProductName());
    infoRow(device,text(u"\u67b6\u6784"),QSysInfo::currentCpuArchitecture());
    infoRow(device,text(u"\u4e3b\u673a\u540d"),QSysInfo::machineHostName());
    auto *resources=makeCard();cards->addWidget(resources,1);
    resources->setInteractive(true);resources->setPerspectiveEnabled(true);
    resources->contentLayout()->setAlignment(Qt::AlignTop);
    resources->contentLayout()->addWidget(label(text(u"\u7cfb\u7edf\u8d44\u6e90"),resources,true));
    const auto metric=[&](const QString &title,TaskProgress *&bar){
        auto *row=new QHBoxLayout;row->addWidget(label(title,resources));bar=new TaskProgress(resources);bar->setTrack(TaskProgress::Track::Thin);row->addWidget(bar,1);resources->contentLayout()->addLayout(row);
    };
    metric(QStringLiteral("CPU"),m_cpuBar);metric(text(u"\u5185\u5b58"),m_memoryBar);metric(text(u"\u78c1\u76d8"),m_diskBar);
    for(auto *bar:{m_cpuBar,m_memoryBar,m_diskBar})bar->setPendingText(QStringLiteral("--"));
    auto *status=makeCard();cards->addWidget(status,1);
    status->setInteractive(true);status->setPerspectiveEnabled(true);
    status->contentLayout()->setAlignment(Qt::AlignTop);
    status->contentLayout()->addWidget(label(text(u"\u7cfb\u7edf\u72b6\u6001"),status,true));
    auto *runningRow=new QHBoxLayout;runningRow->setSpacing(Theme::dp(8));runningRow->addWidget(label(text(u"\u72b6\u6001"),status));runningRow->addStretch();runningRow->addWidget(new StatusBadge(text(u"\u8fd0\u884c\u4e2d"),StatusBadge::State::Online,status));status->contentLayout()->addLayout(runningRow);
    infoRow(status,text(u"\u7248\u672c"),QSysInfo::productVersion());
    infoRow(status,text(u"\u5185\u6838"),QSysInfo::kernelVersion());
    const auto cardMetrics=[cardsHost,cards,device,resources,status]{
        const int spread=Surface::elevationShadowInset(),outer=consoleCardOuterInset();
        cards->setContentsMargins(outer,spread,outer,spread);cards->setSpacing(Theme::dp(consoleCardSpacing));
        const int height=std::max({device->sizeHint().height(),resources->sizeHint().height(),status->sizeHint().height()});cardsHost->setFixedHeight(height+2*Surface::elevationShadowInset());
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,cardsHost,cardMetrics);cardMetrics();
    layout->addWidget(new PageTitle(text(u"\u65e5\u5e38\u5206\u7ec4  \u00b7  \u793a\u4f8b\u6570\u636e"),this,PageTitle::Section));
    const QStringList groups{text(u"\u65e5\u5e38\u5de5\u4f5c"),text(u"\u5a31\u4e50\u4e0e\u5a92\u4f53"),text(u"\u7cfb\u7edf\u7ef4\u62a4")};
    const QList<QStringList> details{{text(u"\u6587\u6863"),text(u"\u6d4f\u89c8\u5668"),text(u"\u5e38\u7528\u5de5\u5177")},{text(u"\u56fe\u7247"),text(u"\u97f3\u4e50"),text(u"\u89c6\u9891")},{text(u"\u66f4\u65b0"),text(u"\u5b58\u50a8")}};
    for(int i=0;i<groups.size();++i){
        auto *surface=makeCard();surface->setObjectName(QStringLiteral("consoleGroupSurface%1").arg(i));
        surface->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        surface->setContentInset(0);
        // The disclosure header, including its visual padding, is one command.
        surface->setContentVerticalInset(0);
        surface->setContentSpacing(0);
        auto *action=new QAction(groups[i],surface);action->setCheckable(true);
        auto *button=new ActionButton(action,QString(),0,surface);
        button->setCheckable(true);button->setSurfaceRadius(10);button->setToolTipsEnabled(false);surface->setInteractive(true);
        button->setFlexibleWidth(true);button->setLeadingAligned(true);button->setObjectName(QStringLiteral("consoleGroup%1").arg(i));
        button->setContentOnly(true);button->setAccessibleName(groups[i]);
        button->setTrailingGlyph(QStringLiteral("chevron-right"));
        auto *summary=new QHBoxLayout(button);summary->setContentsMargins(Theme::dp(16),0,Theme::dp(36),0);summary->setSpacing(Theme::dp(8));
        auto *groupTitle=label(groups[i],button,true);groupTitle->setAttribute(Qt::WA_TransparentForMouseEvents);summary->addWidget(groupTitle);
        auto *count=label(QString(),button);count->setProperty("themeTextRole","secondary");count->setAttribute(Qt::WA_TransparentForMouseEvents);summary->addWidget(count);
        auto *normal=new StatusBadge(QStringLiteral("2"),StatusBadge::State::Online,button);auto *abnormal=new StatusBadge(QStringLiteral("1"),StatusBadge::State::Offline,button);
        normal->setCompact(true);abnormal->setCompact(true);
        normal->setAttribute(Qt::WA_TransparentForMouseEvents);abnormal->setAttribute(Qt::WA_TransparentForMouseEvents);
        summary->addWidget(normal);summary->addWidget(abnormal);summary->addStretch();
        button->setContentVerticalInset(consoleCardVerticalInset);
        auto *model=new QStandardItemModel(surface);
        model->setHorizontalHeaderLabels({text(u"\u540d\u79f0"),text(u"\u5927\u5c0f"),text(u"\u72b6\u6001"),text(u"\u64cd\u4f5c")});
        const double weights[]{.55,.17,.15,.13};
        for(int column=0;column<model->columnCount();++column)
            model->setHeaderData(column,Qt::Horizontal,weights[column],FileModel::ColumnWeightRole);
        const double sizes[][3]{{1.24,3.68,.52},{12.8,6.45,2.16},{4.32,18.6}};
        for(int row=0;row<details[i].size();++row){
            const bool stopped=row==details[i].size()-1;
            auto *name=new QStandardItem(details[i][row]);
            auto *size=new QStandardItem(QLocale().toString(sizes[i][row],'f',2)+QStringLiteral(" GB"));
            auto *state=new QStandardItem(stopped?text(u"\u5df2\u505c\u6b62"):text(u"\u8fd0\u884c\u4e2d"));
            state->setData(stopped,Qt::UserRole);
            for(auto *item:{size,state})item->setTextAlignment(Qt::AlignRight|Qt::AlignVCenter);
            for(auto *item:{name,size,state})item->setEditable(false);
            auto *commands=new QStandardItem;commands->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
            model->appendRow({name,size,state,commands});
        }
        auto *detail=new FileTable(model,surface);detail->setObjectName(QStringLiteral("consoleGroupTable%1").arg(i));
        detail->setPresentation(FileTable::Presentation::CardList);
        detail->horizontalHeader()->hide();
        detail->setAccessibleName(groups[i]);
        const auto statusColors=[normal,abnormal,model]{
            normal->update();abnormal->update();
            const auto font=Theme::compactLabelFont(Theme::auxiliaryFontPixels(),QFont::DemiBold);
            for(int row=0;row<model->rowCount();++row){
                auto *state=model->item(row,2);
                const auto color=state->data(Qt::UserRole).toBool()?Theme::statusErrorTextColor():Theme::statusSuccessTextColor();
                model->item(row,0)->setData(color,FileDelegate::StatusColorRole);
                state->setForeground(color);
                state->setFont(font);
            }
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,surface,statusColors);
        connect(ThemeAppearance::instance(),&ThemeAppearance::changed,surface,statusColors);statusColors();
        const auto refreshSummary=[model,count,normal,abnormal]{
            int okay=0,bad=0;for(int row=0;row<model->rowCount();++row){if(model->item(row,2)->data(Qt::UserRole).toBool())++bad;else ++okay;}
            count->setText(text(u"\u00b7  ")+QString::number(model->rowCount())+text(u" \u9879"));normal->setText(QString::number(okay));abnormal->setText(QString::number(bad));
        };
        connect(model,&QAbstractItemModel::rowsRemoved,surface,refreshSummary);refreshSummary();
        detail->setSortingEnabled(true);detail->setEditTriggers(QAbstractItemView::NoEditTriggers);detail->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        detail->setRowCommands(3,[this,model](const QModelIndex &index,QWidget *parent){
            const QPersistentModelIndex row(index);auto *host=new QWidget(parent);auto *commands=new WrapLayout(host,WrapLayout::Purpose::Commands);
            commands->setAlignment(Qt::AlignRight);
            auto *remove=new QAction(text(u"\u5220\u9664"),host);auto *button=new ActionButton(remove,"trash",0,host,ActionButton::Appearance::Plain);
            button->setConfirmationText(text(u"\u786e\u8ba4\u5220\u9664"));commands->addWidget(button);
            QObject::connect(remove,&QAction::triggered,host,[this,model,row]{if(!row.isValid())return;auto source=QModelIndex(row);while(auto *proxy=qobject_cast<const QAbstractProxyModel *>(source.model()))source=proxy->mapToSource(source);if(source.isValid()&&source.model()==model)SmoothScroll::preserveViewportDuringLayout(this,[model,source]{model->removeRow(source.row());});});return host;
        });
        const auto tableSize=[detail,model]{detail->setFixedHeight(model->rowCount()*detail->verticalHeader()->defaultSectionSize()+detail->cardListBottomInset());};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,detail,tableSize);
        connect(model,&QAbstractItemModel::rowsRemoved,detail,tableSize);tableSize();
        auto *detailHost=new QWidget(surface);auto *detailSlot=new QVBoxLayout(detailHost);
        detailSlot->setSizeConstraint(QLayout::SetNoConstraint);
        detailSlot->addWidget(detail,0,Qt::AlignTop);
        const auto sectionMetrics=[detailSlot]{detailSlot->setContentsMargins(0,Theme::dp(3),0,0);};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,detailHost,sectionMetrics);sectionMetrics();
        detailHost->hide();surface->contentLayout()->addWidget(button);surface->contentLayout()->addWidget(detailHost);
        connect(action,&QAction::toggled,detailHost,[this,surface,detailHost](bool open){surface->setSectionExpanded(detailHost,this,open);});
        connect(action,&QAction::toggled,detail,[detail](bool open){if(!open){detail->clearSelection();detail->setCurrentIndex(QModelIndex());}});
        connect(action,&QAction::toggled,surface,[surface](bool open){surface->setInteractive(!open);});
        connect(action,&QAction::toggled,button,[button](bool open){button->setTrailingGlyph(open?QStringLiteral("chevron-down"):QStringLiteral("chevron-right"));});
        auto *slot=new QHBoxLayout;
        const auto slotMetrics=[slot]{const int inset=consoleCardOuterInset();slot->setContentsMargins(inset,0,inset,0);};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,surface,slotMetrics);slotMetrics();
        slot->addWidget(surface);layout->addLayout(slot);
    }
    layout->addStretch();
    const auto metrics=[layout,profileRow]{
        layout->setContentsMargins(Theme::pageMargins());
        PageEdgeLayout::registerLayout(layout,Theme::pageMargins().left());
        layout->setSpacing(Theme::dp(Theme::controlSpacing));
        profileRow->setContentsMargins(Theme::dp(12),Theme::dp(12),0,0);
        profileRow->setSpacing(Theme::dp(12));
        layout->invalidate();
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();
    connect(avatarAction,&QAction::triggered,this,[this]{
        AppMenu menu(this);
        auto *upload=menu.addAction(text(u"\u9009\u62e9\u5934\u50cf"));
        auto *remove=menu.addAction(text(u"\u79fb\u9664\u5934\u50cf"));
        auto *selected=menu.exec(m_avatar->mapToGlobal(QPoint(0,m_avatar->height())));
        if(selected==upload)chooseAvatar();
        else if(selected==remove){DocumentPreview::cancel(this);if(RuntimePaths::setUserData("console/avatar",QString()))updateAvatar();else AppToast::show(this,text(u"\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);}
    });
    connect(m_monitor,&ResourceMonitor::sampleChanged,this,&ConsolePage::updateSample);
    connect(FileVolumes::instance(),&FileVolumes::changed,this,[this]{updateDisk();});
    connect(ThemeAppearance::instance(),&ThemeAppearance::changed,m_avatar,[this]{m_avatar->setAvatarStatus(Theme::statusSuccessMarkerColor());});
    window()->installEventFilter(this);updateAvatar();updateSample();updateDisk();
}
ConsolePage::~ConsolePage(){DocumentPreview::cancel(this);disconnect(m_monitor,nullptr,this,nullptr);m_monitor->setSystemConsumerActive(this,false);}
void ConsolePage::showEvent(QShowEvent *event){QWidget::showEvent(event);updateActivity();FileVolumes::instance()->requestSystemCapacity();}
void ConsolePage::hideEvent(QHideEvent *event){m_monitor->setSystemConsumerActive(this,false);DocumentPreview::cancel(this);QWidget::hideEvent(event);}
bool ConsolePage::eventFilter(QObject *object,QEvent *event){if(object==window()&&event->type()==QEvent::WindowStateChange)updateActivity();return QWidget::eventFilter(object,event);}
void ConsolePage::updateActivity(){m_monitor->setSystemConsumerActive(this,isVisible()&&!window()->isMinimized());}
void ConsolePage::updateSample(){
    const auto sample=m_monitor->displaySample();const double cpu=sample.value("systemCpu",-1).toDouble();
    m_cpuBar->setProgress(cpu<0?0:qRound(cpu),cpu<0?0:100);m_cpuBar->setWarning(cpu>=90);
    const auto total=sample.value("systemMemoryTotal").toULongLong(),available=sample.value("systemMemoryAvailable").toULongLong();
    const auto used=available<=total?total-available:0;
    m_memoryBar->setToolTip(total?bytes(used)+QStringLiteral(" / ")+bytes(total):text(u"\u6682\u4e0d\u53ef\u7528"));m_memoryBar->setProgress(used,total);m_memoryBar->setWarning(total&&double(used)/total>=.9);
}
void ConsolePage::updateDisk(){
    const auto capacity=FileVolumes::instance()->capacity(FileVolumes::systemRoot(),false);
    const auto total=capacity.first,free=capacity.second;const auto used=total>0&&free>=0&&free<=total?total-free:0;
    m_diskBar->setToolTip(total>0?bytes(used)+QStringLiteral(" / ")+bytes(total):text(u"\u6682\u4e0d\u53ef\u7528"));m_diskBar->setProgress(used,qMax<qint64>(0,total));m_diskBar->setWarning(total>0&&double(used)/total>=.9);
}
void ConsolePage::updateAvatar(){
    const auto encoded=RuntimePaths::userData("console/avatar").toString().toLatin1();
    QImage image;if(encoded.size()<=1024*1024)image=QImage::fromData(QByteArray::fromBase64(encoded),"PNG");
    auto *action=findChild<QAction *>("consoleAvatarAction");
    if(image.isNull()){action->setIcon(QIcon());m_avatar->setGlyph(QStringLiteral("account"));}
    else {m_avatar->setGlyph(QString());action->setIcon(QIcon(QPixmap::fromImage(image)));}
}
void ConsolePage::chooseAvatar(){
    AppDialog::selectPaths(this,AppDialog::FileSelection::OpenFile,text(u"\u9009\u62e9\u5934\u50cf"),{},QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp)"),[this](const QStringList &paths){
    if(paths.isEmpty())return;const auto path=paths.first();
    const QFileInfo info(path);if(!info.isFile()||info.size()>16*1024*1024){AppToast::show(this,text(u"\u56fe\u7247\u65e0\u6548\u6216\u5927\u4e8e 16 MB"),AppToast::Level::Error);return;}
    DocumentPreview::cancel(this);DocumentPreview::request(this,path,[this](DocumentPreview::Result result){
        auto image=std::move(result.image);
        if(image.isNull()){AppToast::show(this,text(u"\u56fe\u7247\u8bfb\u53d6\u5931\u8d25"),AppToast::Level::Error);return;}
        auto *crop=new ImageView;crop->setObjectName("avatarCropView");crop->setAvatarCropEnabled(true);crop->setImage(std::move(image));
        crop->setMinimumSize(Theme::dp(280),Theme::dp(280));
        AppDialog::form(this,text(u"\u8c03\u6574\u5934\u50cf"),crop,text(u"\u5e94\u7528"),[this,crop]{
            const auto result=crop->croppedImage();QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);
            if(result.isNull()||!result.save(&buffer,"PNG")||png.size()>512*1024||!RuntimePaths::setUserData("console/avatar",QString::fromLatin1(png.toBase64()))){AppToast::show(this,text(u"\u5934\u50cf\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);return false;}
            updateAvatar();return true;
        });
    },1024,1024);
    });
}
