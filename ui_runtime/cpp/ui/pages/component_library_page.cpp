#include "component_library_page.h"
#include "page_edge_layout.h"
#include "files_page.h"
#include "generated_application_info.h"
#include <QFileInfo>
#include "../controls/action_button.h"
#include "../controls/entry_slide.h"
#include "../controls/app_dialog.h"
#include "../controls/app_menu.h"
#include "../controls/menu_list.h"
#include "../controls/app_toast.h"
#include "../controls/check_box.h"
#include "../controls/color_palette_popup.h"
#include "../controls/file_table.h"
#include "../delegates/file_delegate.h"
#include "../controls/file_browser.h"
#include "../controls/file_tree.h"
#include "../controls/file_tiles.h"
#include "../controls/path_bar.h"
#include "../controls/title_tab_bar.h"
#include "../controls/segmented_control.h"
#include "../models/file_hierarchy.h"
#include "../controls/markdown_view.h"
#include "../controls/image_view.h"
#include "../controls/number_input.h"
#include "../controls/option_select.h"
#include "../controls/page_title.h"
#include "../controls/release_notes_view.h"
#include "../controls/scale_slider.h"
#include "../controls/separator.h"
#include "../controls/side_navigation.h"
#include "../controls/surface.h"
#include "../controls/task_progress.h"
#include "../controls/status_badge.h"
#include "../controls/text_input.h"
#include "../controls/wrapped_text_input.h"
#include "../controls/selectable_label.h"
#include "../controls/elided_label.h"
#include "../controls/title_menu_bar.h"
#include "../controls/wrap_layout.h"
#include "../controls/notice_tip.h"
#include "../controls/navigation_splitter.h"
#include "../controls/version_history_menu.h"
#include "../controls/file_bookmarks_menu.h"
#include "../../runtime/update/update_controller.h"
#include "../theme/theme.h"
#include "../controls/icon_gallery.h"
#include <QActionGroup>
#include <QLabel>
#include <QVBoxLayout>
#include <QStandardItemModel>

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
QLabel *label(const QString &value,QWidget *parent){
    auto *result=new SelectableLabel(value,parent,false,true);
    result->setWordWrap(true);
    result->setProperty("scaleManaged",true);
    const auto refresh=[result]{result->setFont(Theme::font(Theme::bodyFontPixels()));result->setPalette(Theme::palette(result));};
    QObject::connect(Theme::notifier(),&Theme::Notifier::scaleChanged,result,refresh);refresh();
    return result;
}
ActionButton *button(QWidget *parent,const QString &name,const QString &glyph={},
                     ActionButton::Appearance appearance=ActionButton::Appearance::Outline){
    auto *action=new QAction(name,parent);
    return new ActionButton(action,glyph,0,parent,appearance);
}
void sample(WrapLayout *layout,const QString &name,QWidget *control){
    auto *box=new QWidget;box->setObjectName("librarySample");
    auto *column=new QVBoxLayout(box);column->setContentsMargins(0,0,0,0);
    column->addWidget(label(name,box));
    auto *card=dynamic_cast<Surface *>(control);
    QVBoxLayout *cardSlot=nullptr;
    if(card){auto *host=new QWidget(box);cardSlot=new QVBoxLayout(host);cardSlot->addWidget(control);column->addWidget(host);}
    else column->addWidget(control);
    column->addStretch();
    const auto refresh=[box,column,control,cardSlot]{
        if(cardSlot){const int spread=Surface::elevationShadowInset();cardSlot->setContentsMargins(spread,spread,spread,spread+Surface::elevationShadowOffset());}
        box->setFixedWidth(qMax(Theme::dp(Theme::galleryItemWidth),control->minimumWidth()));
        column->setSpacing(Theme::dp(8));
    };
    QObject::connect(Theme::notifier(),&Theme::Notifier::scaleChanged,box,refresh);refresh();
    control->setAccessibleName(name);control->setObjectName("libraryControl");
    layout->addWidget(box);
}
void popup(ActionButton *anchor,bool paired=false,bool reorder=false){
    auto *menu=new AppMenu(anchor);
    menu->setToggleAnchor(anchor);
    if(paired){
        menu->addActionPair(menu->addAction(text(u"\u590d\u5236")),menu->addAction(text(u"\u7c98\u8d34")));
        menu->addActionPair(menu->addAction(text(u"\u526a\u5207")),menu->addAction(text(u"\u5220\u9664")));menu->addSeparator();
    }
    menu->addAction(text(u"普通命令 / Action"));
    auto *check=menu->addAction(text(u"圆形勾选 / Checked"));check->setCheckable(true);check->setChecked(true);
    auto *disabled=menu->addAction(text(u"禁用命令 / Disabled"));disabled->setEnabled(false);
    menu->addSeparator();
    menu->addSubMenu(text(u"子菜单 / Submenu"))->addAction(text(u"子项 / Item"));
    if(reorder){int row=0;for(auto *action:menu->actions())if(!action->isSeparator())menu->presentCommand(action)->setProperty("menuRowId",QString("demo-%1").arg(row++));menu->refreshContentLayout();menu->setRowOrder(menu->rowOrder(),[](const auto &){});}
    QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    menu->popup(anchor->mapToGlobal(QPoint(0,anchor->height())));
}
}

QStringList ComponentLibraryPage::categories(){
    return {text(u"按钮与变体"),text(u"输入与选择"),text(u"进度与滑杆"),text(u"菜单与反馈"),
            text(u"颜色选择"),text(u"文本与文档"),text(u"容器与导航"),text(u"列表与表格"),text(u"\u56fe\u6807")};
}
ComponentLibraryPage::ComponentLibraryPage(QWidget *parent,int initialCategory):QWidget(parent),
    m_categories(new OptionSelect(this)),m_layout(new QVBoxLayout(this)){
    setObjectName("componentLibraryPage");setProperty("scaleManaged",true);
    m_layout->addWidget(new PageTitle(text(u"组件库"),this));
    m_categories->setObjectName("componentLibraryCategory");
    m_categories->setAccessibleName(text(u"组件分类"));m_categories->addItems(categories());
    m_categories->setCurrentIndex(qBound(0,initialCategory,m_categories->count()-1));
    m_layout->addWidget(m_categories,0,Qt::AlignLeft);
    connect(m_categories,qOverload<int>(&QComboBox::currentIndexChanged),this,&ComponentLibraryPage::showCategory);
    const auto refresh=[this]{m_layout->setContentsMargins(Theme::pageMargins());PageEdgeLayout::registerLayout(m_layout,Theme::pageMargins().left());m_layout->setSpacing(Theme::dp(Theme::controlSpacing+4));};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);refresh();showCategory(m_categories->currentIndex());
}
int ComponentLibraryPage::currentCategory() const{return m_categories->currentIndex();}
void ComponentLibraryPage::setCurrentCategory(int index){if(index>=0&&index<m_categories->count())m_categories->setCurrentIndex(index);}
void ComponentLibraryPage::showCategory(int index){
    delete m_content;
    m_content=new QWidget(this);m_content->setObjectName("componentLibraryContent");
    m_content->setProperty("category",index);
    m_layout->addWidget(m_content,1);
    auto *column=new QVBoxLayout(m_content);column->setContentsMargins(0,0,0,0);
    auto *gallery=new QWidget(m_content);auto *flow=new WrapLayout(gallery,WrapLayout::Purpose::Gallery);
    column->addWidget(gallery);column->addStretch();
    if(index==0){
        auto *outlineOnly=button(gallery,QStringLiteral("OutlineOnly"),{},ActionButton::Appearance::OutlineOnly);
        sample(flow,QStringLiteral("ActionButton / OutlineOnly"),outlineOnly);
        outlineOnly->setProperty("catalogVariant","outline-only");
        auto *twoLine=button(gallery,QStringLiteral("Server"),"server",ActionButton::Appearance::OutlineOnly);
        twoLine->setSecondaryLabel(QStringLiteral("root@example.invalid"));
        twoLine->setLeadingAligned(true);
        auto *removeServer=button(twoLine,{},"close-action",ActionButton::Appearance::Danger);
        removeServer->setConfirmationText(text(u"\u786e\u8ba4\u5220\u9664"));
        twoLine->setTrailingControl(removeServer);
        sample(flow,QStringLiteral("ActionButton / Two lines with trailing command"),twoLine);
        twoLine->setProperty("catalogVariant","two-line-trailing-command");
        auto *secretAction=new QAction("Server",gallery);
        auto *secretRow=new ActionButton(secretAction,"server",0,gallery,ActionButton::Appearance::OutlineOnly);
        secretRow->setSecondarySecretText("root@","192.0.2.19",true);
        secretAction->setData(true);
        connect(secretAction,&QAction::triggered,secretRow,[secretAction,secretRow]{const bool hidden=!secretAction->data().toBool();secretAction->setData(hidden);secretRow->setSecondarySecretText("root@","192.0.2.19",hidden);});
        sample(flow,QStringLiteral("ActionButton / Secondary secret text"),secretRow);
        secretRow->setProperty("catalogVariant","secondary-secret-text");
        auto *accountRow=button(gallery,QStringLiteral("mail@example.invalid"),{});
        auto *loggedIn=button(accountRow,{},"check");loggedIn->setIconOnly(true);
        auto *removeAccount=button(accountRow,{},"close-action",ActionButton::Appearance::Danger);
        removeAccount->setConfirmationText(text(u"\u786e\u8ba4\u5220\u9664"));
        accountRow->setTrailingControls({loggedIn,removeAccount});
        sample(flow,QStringLiteral("ActionButton / Multiple trailing commands"),accountRow);
        accountRow->setProperty("catalogVariant","multiple-trailing-commands");
        auto *slidePanel=new QWidget(gallery);auto *slideLayout=new QVBoxLayout(slidePanel);
        auto *slideContent=new QLabel(QStringLiteral("First view"),slidePanel);slideContent->setMinimumSize(Theme::dp(150),Theme::dp(50));slideContent->setAlignment(Qt::AlignCenter);slideLayout->addWidget(slideContent);
        auto *slideCommand=button(slidePanel,QStringLiteral("Switch view"),"forward");slideLayout->addWidget(slideCommand);
        connect(slideCommand,&QAbstractButton::clicked,slidePanel,[slidePanel,slideContent]{
            const auto before=EntrySlide::capture(slideContent);const auto oldContent=slideContent->mapTo(slidePanel->window(),QPoint());const auto oldPanel=slidePanel->pos();
            const bool forward=slideContent->text()==QStringLiteral("First view");slideContent->setText(forward?QStringLiteral("Second view"):QStringLiteral("First view"));
            EntrySlide::start(slidePanel,slideContent,before,oldContent,oldPanel,forward,{});
        });
        sample(flow,QStringLiteral("EntrySlide / Bounded transition"),slidePanel);slidePanel->setProperty("catalogVariant","entry-slide");
        const QStringList iconTextIds{"icon-text-plain","icon-text-primary","icon-text-outline","icon-text-danger"};
        const QStringList iconTextStyles{"Plain","Primary","Outline","Danger"};
        for(int appearance=0;appearance<4;++appearance){
            auto *control=button(gallery,text(u"图文按钮"),"trash",static_cast<ActionButton::Appearance>(appearance));
            sample(flow,text(u"图文按钮 / ActionButton · ")+iconTextStyles[appearance],control);control->setProperty("catalogVariant",iconTextIds[appearance]);
        }
        auto *borderOnly=button(gallery,text(u"\u4ec5\u8fb9\u7ebf"),"plus",ActionButton::Appearance::BorderOnly);
        sample(flow,text(u"\u4ec5\u8fb9\u7ebf / ActionButton"),borderOnly);
        borderOnly->setProperty("catalogVariant","icon-text-border-only");
        auto *clearSelection=button(gallery,text(u"已选择 1 项"),"close-action",ActionButton::Appearance::Outline);
        sample(flow,text(u"清除选择 / ActionButton · IconText · Outline"),clearSelection);clearSelection->setProperty("catalogVariant","selection-clear");
        auto *reveal=button(gallery,text(u"\u6536\u85cf\u5f53\u524d\u9875\u9762"),"star");reveal->setLabelRevealOnHover(true);
        sample(flow,text(u"\u60ac\u505c\u5c55\u5f00 / ActionButton"),reveal);reveal->setProperty("catalogVariant","hover-label-reveal");
        auto *confirm=button(gallery,{},"close-action");confirm->setConfirmationText(text(u"\u786e\u8ba4\u5220\u9664"));
        sample(flow,text(u"\u4e8c\u6b21\u786e\u8ba4 / ActionButton"),confirm);confirm->setProperty("catalogVariant","inline-confirmation");
        const QStringList materials={text(u"普通 / Flat"),text(u"通透玻璃 / Glass"),text(u"透明玻璃 / ClearGlass")};
        const QStringList appearances={text(u"简洁 / Plain"),text(u"主要 / Primary"),text(u"描边 / Outline"),text(u"危险 / Danger")};
        for(int material=0;material<3;++material)for(int appearance=0;appearance<4;++appearance){
            auto *control=button(gallery,text(u"示例按钮"),{},static_cast<ActionButton::Appearance>(appearance));
            control->setMaterial(static_cast<PixelPaint::ButtonMaterial>(material));
            control->setProperty("libraryMaterial",material);control->setProperty("libraryAppearance",appearance);
            connect(control,&QAbstractButton::clicked,m_content,[this]{AppToast::show(this,text(u"按钮已点击"));});
            sample(flow,materials[material]+" · "+appearances[appearance]+" / ActionButton",control);
        }
        for(const auto &icon:QStringList{"plus","download","more","close-action"}){
            auto *control=button(gallery,icon,icon);control->setIconOnly(true);control->setToolTip(icon);
            sample(flow,text(u"图标按钮 / ActionButton · ")+icon,control);
        }
        auto *action=new QAction(text(u"已选中"),gallery);action->setCheckable(true);action->setChecked(true);
        auto *selected=new ActionButton(action,"pin",0,gallery);
        selected->setProperty("libraryCheckable",true);
        sample(flow,text(u"切换按钮 / ActionButton · Checkable"),selected);
        auto *disabled=button(gallery,text(u"不可用"));disabled->setEnabled(false);
        sample(flow,text(u"禁用按钮 / ActionButton · Disabled"),disabled);
        auto *active=button(gallery,text(u"下载中"),{},ActionButton::Appearance::Danger);
        active->setActivityRunning(true);
        sample(flow,text(u"活动扫光 / ActivitySweep · ActionButton"),active);active->setObjectName("libraryActivity");
        connect(active,&QAbstractButton::clicked,active,[active]{active->setActivityRunning(!active->activityRunning());});
    }else if(index==1){
        auto *input=new TextInput;input->setPlaceholderText(text(u"输入文本"));
        auto *accessory=new QAction(input);accessory->setToolTip(text(u"设置"));input->setTrailingAction(accessory,"settings")->setProperty("catalogVariant","trailing-settings");
        sample(flow,text(u"文本框 / TextInput"),input);
        auto *fileDrop=new TextInput;fileDrop->setPlaceholderText(QStringLiteral("Drop a local file"));fileDrop->setProperty("catalogVariant","local-file-drop");
        fileDrop->acceptLocalFileDrops([fileDrop](const QString &path){fileDrop->setText(path);});sample(flow,QStringLiteral("TextInput / Local file drop"),fileDrop);

        auto *wrapped=new WrappedTextInput;wrapped->setPlainText(QString::fromLatin1(ApplicationInfo::product));
        wrapped->setFixedHeight(Theme::actionHeight()*2);
        sample(flow,"WrappedTextInput",wrapped);
        auto *password=new TextInput;password->setEchoMode(QLineEdit::Password);password->setText("example");
        sample(flow,text(u"密码框 / TextInput · Password"),password);
        auto *number=new NumberInput;number->setRange(1,65535);number->setValue(1080);sample(flow,text(u"数值输入 / NumberInput"),number);
        auto *options=new OptionSelect;options->addItems({"SOCKS5","HTTP","HTTPS"});sample(flow,text(u"下拉选择 / OptionSelect"),options);
        for(bool checked:{false,true}){
            auto *control=new CheckBox(text(checked?u"已勾选":u"未勾选"));control->setChecked(checked);
            control->setProperty("catalogVariant",checked?"square-checked":"square-unchecked");
            sample(flow,text(checked?u"复选框 / CheckBox · Checked":u"复选框 / CheckBox · Unchecked"),control);
        }
        auto *disabled=new CheckBox(text(u"禁用勾选"));disabled->setChecked(true);disabled->setEnabled(false);
        disabled->setProperty("catalogVariant","square-disabled");
        sample(flow,text(u"复选框 / CheckBox · Disabled"),disabled);
        for(bool checked:{false,true}){
            auto *control=new CheckBox(text(checked?u"已勾选":u"未勾选"));control->setShape(CheckBox::Shape::Circle);control->setChecked(checked);
            control->setProperty("catalogVariant",checked?"circle-checked":"circle-unchecked");
            sample(flow,checked?"CheckBox · Circle · Checked":"CheckBox · Circle · Unchecked",control);
        }
        auto *circleDisabled=new CheckBox(text(u"禁用勾选"));circleDisabled->setShape(CheckBox::Shape::Circle);
        circleDisabled->setChecked(true);circleDisabled->setEnabled(false);circleDisabled->setProperty("catalogVariant","circle-disabled");
        sample(flow,"CheckBox · Circle · Disabled",circleDisabled);
        sample(flow,text(u"分段选择 / SegmentedControl"),new SegmentedControl({text(u"列表"),text(u"树状"),text(u"平铺")},gallery));
    }else if(index==2){
        auto *progress=new TaskProgress;progress->setProperty("catalogVariant","progress-standard");progress->setProgress(45,100);
        sample(flow,text(u"进度条 / TaskProgress · 45%"),progress);
        for(int value:{0,100}){auto *bar=new TaskProgress;bar->setProgress(value,100);sample(flow,"TaskProgress · "+QString::number(value)+"%",bar);}
        auto *thinProgress=new TaskProgress;thinProgress->setProperty("catalogVariant","progress-thin");thinProgress->setTrack(TaskProgress::Track::Thin);thinProgress->setProgress(45,100);sample(flow,"TaskProgress / Thin",thinProgress);
        auto *slider=new ScaleSlider;slider->setRange(0,100);slider->setValue(45);
        connect(slider,&QSlider::valueChanged,progress,[progress](int value){progress->setProgress(value,100);});
        sample(flow,text(u"百分比滑杆 / ScaleSlider · UiScale"),slider);
        auto *palette=new ScaleSlider(nullptr,ScaleSlider::Purpose::Palette);palette->setRange(0,1000);palette->setValue(500);
        sample(flow,text(u"精细滑杆 / ScaleSlider · Palette"),palette);
        auto *viewZoom=new ScaleSlider(nullptr,ScaleSlider::Purpose::ViewZoom);viewZoom->setRange(60,200);viewZoom->setValue(100);
        sample(flow,"ScaleSlider / ViewZoom",viewZoom);
    }else if(index==3){
        auto *menu=button(gallery,text(u"打开菜单"),"chevron-down");
        menu->setProperty("catalogVariant","menu-commands");
        connect(menu,&QAbstractButton::clicked,m_content,[menu]{popup(menu);});sample(flow,text(u"\u547d\u4ee4\u83dc\u5355\u00b7\u666e\u901a / AppMenu"),menu);
        auto *paired=button(gallery,text(u"\u540c\u884c\u547d\u4ee4"),"chevron-down");paired->setProperty("catalogVariant","menu-paired-commands");
        connect(paired,&QAbstractButton::clicked,m_content,[paired]{popup(paired,true);});sample(flow,text(u"\u547d\u4ee4\u83dc\u5355\u00b7\u540c\u884c\u6309\u94ae / AppMenu"),paired);
        auto *reorder=button(gallery,"Reorder commands","chevron-down");reorder->setProperty("catalogVariant","menu-reorderable-commands");
        connect(reorder,&QAbstractButton::clicked,m_content,[reorder]{popup(reorder,true,true);});sample(flow,"AppMenu / native row drag",reorder);
        for(int variant=0;variant<3;++variant){const bool retained=variant==1,context=variant==2;
            auto *policy=button(gallery,context?"Context target selection":retained?"Retained selection":"Transient pointer selection","chevron-down");
            policy->setProperty("catalogVariant",context?"menu-context-target":retained?"menu-retained-selection":"menu-transient-selection");
            connect(policy,&QAbstractButton::clicked,m_content,[policy,retained,context]{
                auto *menu=new AppMenu(policy);menu->setToggleAnchor(policy);auto *list=new MenuList(menu);auto *model=new QStandardItemModel(list);
                model->appendRow(new QStandardItem("First"));model->appendRow(new QStandardItem("Second"));list->setCommandModel(model);
                list->setSelectionPaintPolicy(retained?MenuList::SelectionPaintPolicy::Retained:MenuList::SelectionPaintPolicy::TransientPointer);menu->addContentWidget(list);
                if(context){list->setContextMenuPolicy(Qt::CustomContextMenu);QObject::connect(list,&QWidget::customContextMenuRequested,menu,[list,menu](QPoint point){const auto index=list->indexAt(point);if(!index.isValid())return;AppMenu options(menu);options.setDismissalGuard(list->viewport());options.addAction("Context command");list->setContextTarget(index,&options);options.exec(list->viewport()->mapToGlobal(point));});}
                QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(policy->mapToGlobal(QPoint(0,policy->height())));
            });sample(flow,"MenuList / selection policy",policy);
        }
        auto *checks=button(gallery,text(u"\u52fe\u9009\u5217\u8868"),"chevron-down");checks->setProperty("catalogVariant","menu-check-list");
        connect(checks,&QAbstractButton::clicked,m_content,[checks]{
            auto *popup=new AppMenu(checks);popup->setToggleAnchor(checks);
            auto *list=new MenuList(popup);auto *model=new QStandardItemModel(list);
            for(const auto &title:QStringList{text(u"\u540d\u79f0"),text(u"\u6587\u4ef6\u5927\u5c0f"),text(u"\u7c7b\u578b"),text(u"\u4fee\u6539\u65f6\u95f4")}){
                auto *item=new QStandardItem(title);item->setData(model->rowCount()==2?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);model->appendRow(item);
            }
            list->setCommandModel(model);popup->addContentWidget(list);
            QObject::connect(list,&QAbstractItemView::clicked,model,[model](const QModelIndex &index){model->setData(index,index.data(Qt::CheckStateRole)==Qt::Checked?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);});
            QObject::connect(popup,&QMenu::aboutToHide,popup,&QObject::deleteLater);popup->popup(checks->mapToGlobal(QPoint(0,checks->height())));
        });sample(flow,text(u"\u5217\u8868\u83dc\u5355\u00b7\u52fe\u9009 / MenuList"),checks);
        auto *bookmarks=button(gallery,text(u"\u6536\u85cf"),"star");
        bookmarks->setProperty("catalogVariant","menu-bookmark-tree");
        connect(bookmarks,&QAbstractButton::clicked,m_content,[this,bookmarks]{showFileBookmarksMenu(m_content,bookmarks,[this](const QString &path,bool){AppToast::show(this,path);},[this](const QString &path,bool folder){FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=folder?path:QFileInfo(path).absolutePath();if(!folder)state.selection={path};FilesPage::openDirectory(m_content,state);});});
        sample(flow,text(u"\u5217\u8868\u83dc\u5355\u00b7\u6536\u85cf\u6811\u72b6 / FileBookmarksMenu"),bookmarks);
        auto *controller=new UpdateProtocol::UpdateController({},m_content);
        auto *history=button(gallery,text(u"\u7248\u672c\u5386\u53f2"));
        history->setProperty("catalogVariant","menu-history");
        connect(history,&QAbstractButton::clicked,m_content,[this,history,controller]{showVersionHistoryMenu(m_content,history,controller);});
        sample(flow,text(u"\u5217\u8868\u83dc\u5355\u00b7\u7248\u672c\u5386\u53f2 / VersionHistoryMenu"),history);history->setObjectName("libraryVersionHistory");
        auto *form=button(gallery,text(u"\u8868\u5355\u83dc\u5355"),"chevron-down");form->setProperty("catalogVariant","menu-form");
        auto *rowCommands=button(gallery,QStringLiteral("Menu row commands"),"chevron-down");rowCommands->setProperty("catalogVariant","menu-trailing-commands");
        connect(rowCommands,&QAbstractButton::clicked,m_content,[rowCommands]{
            auto *menu=new AppMenu(rowCommands);menu->setToggleAnchor(rowCommands);
            auto *list=new MenuList(menu);auto *model=new QStandardItemModel(list);
            for(int i=0;i<4;++i){
                auto *item=new QStandardItem(QStringLiteral("Account %1").arg(i+1));MenuRowActions commands;
                if(i==0){auto *check=new QAction(QStringLiteral("Active"),model);check->setProperty("glyph","check");commands.commands.append(check);}
                auto *remove=new QAction(QStringLiteral("Remove"),model);remove->setProperty("glyph","close-action");remove->setProperty("confirmationText",text(u"\u786e\u8ba4\u5220\u9664"));commands.commands.append(remove);
                QObject::connect(remove,&QAction::triggered,menu,&QMenu::close);
                item->setData(QVariant::fromValue(commands),MenuList::TrailingActionsRole);model->appendRow(item);
            }
            list->setCommandModel(model);menu->addContentWidget(list);
            QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(rowCommands->mapToGlobal(QPoint(0,rowCommands->height())));
        });sample(flow,QStringLiteral("MenuList / Trailing commands"),rowCommands);
        connect(form,&QAbstractButton::clicked,m_content,[form]{
            auto *menu=new AppMenu(form);menu->setToggleAnchor(form);auto *body=new QWidget(menu);
            auto *layout=AppMenu::contentLayout(body,AppMenu::ContentLayout::Form);
            layout->addWidget(label(text(u"\u83dc\u5355\u5185\u5bb9"),body));
            auto *field=new TextInput(body);field->setPlaceholderText(text(u"\u8f93\u5165\u6587\u672c"));layout->addWidget(field);
            auto *confirm=new QAction(text(u"\u786e\u5b9a"),body);layout->addWidget(new ActionButton(confirm,{},0,body,ActionButton::Appearance::Primary),0,Qt::AlignRight);
            QObject::connect(confirm,&QAction::triggered,menu,&QMenu::close);menu->addContentWidget(body);
            QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(form->mapToGlobal(QPoint(0,form->height())));
        });sample(flow,text(u"\u516c\u5171\u83dc\u5355\u8868\u5355\u5e03\u5c40 / AppMenu"),form);
        const QStringList tones={text(u"普通"),text(u"成功"),text(u"警告"),text(u"错误")};
        for(int tone=0;tone<4;++tone){
            auto *trigger=button(gallery,tones[tone]);
            connect(trigger,&QAbstractButton::clicked,m_content,[this,tone,tones]{AppToast::show(this,tones[tone]+text(u"提示 / AppToast"),static_cast<AppToast::Level>(tone));});
            sample(flow,"AppToast · "+tones[tone],trigger);
        }
        const QStringList dialogs={"Message","Input","Password","Confirm","Choice","Progress"};
        for(int kind=0;kind<dialogs.size();++kind){
            auto *trigger=button(gallery,dialogs[kind]);
            connect(trigger,&QAbstractButton::clicked,m_content,[this,kind]{
                const auto title=text(u"弹窗示例 / AppDialog"),message=text(u"组件库示例");
                if(kind==0)AppDialog::message(this,title,message);
                else if(kind==1)AppDialog::input(this,title,message,[](QString){});
                else if(kind==2)AppDialog::password(this,title,message,[](QString){});
                else if(kind==3)AppDialog::confirm(this,title,message,[]{});
                else if(kind==4)AppDialog::choice(this,title,message,text(u"确定"),[]{},text(u"稍后"),[]{});
                else AppDialog::progress(this,title,message,[]{});
            });sample(flow,"AppDialog · "+dialogs[kind],trigger);
        }
        auto *hint=button(gallery,text(u"悬停提示"),"about");hint->setToolTip(text(u"浮动提示 / AppToolTip"));
        sample(flow,text(u"悬停提示 / AppToolTip"),hint);
        auto *notice=button(gallery,text(u"新版提示"));auto *callout=new NoticeTip(notice);
        notice->setProperty("catalogVariant","notice-attention");
        connect(notice,&QAbstractButton::clicked,callout,[callout]{callout->setRequested(!callout->bubble(),"catalog",text(u"新版！"));});
        connect(callout,&NoticeTip::activated,callout,[callout]{callout->setRequested(false,"catalog",{});});
        sample(flow,text(u"常驻提示 / NoticeTip"),notice);
        auto *persistent=button(gallery,text(u"\u5f15\u5bfc\u63d0\u793a"));persistent->setProperty("catalogVariant","notice-informational-persistent");
        auto *instruction=new NoticeTip(persistent);instruction->setDismissible(false);instruction->setInformational(true);instruction->setPlacement(AppToolTip::Placement::Below);
        connect(persistent,&QAbstractButton::clicked,instruction,[instruction]{instruction->setRequested(!instruction->bubble(),"catalog-instruction",text(u"\u4e0a\u65b9\u53ef\u53f3\u952e\u83dc\u5355"));});
        sample(flow,text(u"\u5e38\u9a7b\u5f15\u5bfc / NoticeTip"),persistent);
    }else if(index==4){
        auto *palette=button(gallery,text(u"\u6253\u5f00\u4e3b\u9898\u8c03\u8272\u677f"));
        palette->setProperty("catalogVariant","palette-with-presets");
        auto *palettePopup=new ColorPalettePopup(palette,ColorPalettePopup::Persistence::PreviewOnly);
        connect(palette,&QAbstractButton::clicked,palettePopup,[palettePopup,palette]{palettePopup->toggleNear(palette);});
        sample(flow,text(u"\u4e3b\u9898\u8c03\u8272\u677f / ColorPalettePopup"),palette);
        auto *brightness=new ScaleSlider(nullptr,ScaleSlider::Purpose::Palette);brightness->setRange(-1000,1000);brightness->setValue(0);
        sample(flow,text(u"明度滑杆 / ScaleSlider · Palette"),brightness);
    }else if(index==5){
        auto *elided=new ElidedLabel(gallery,Qt::ElideMiddle);
        elided->setText(QStringLiteral("archive/folder/long-current-file-name.7z"));
        elided->setFixedWidth(Theme::dp(160));
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,elided,[elided]{elided->setFixedWidth(Theme::dp(160));});
        sample(flow,"ElidedLabel / Single line",elided);
        auto *image=new ImageView;QImage raster(160,90,QImage::Format_RGB32);raster.fill(Theme::accent);image->setImage(std::move(raster));image->setMinimumSize(200,120);
        sample(flow,"ImageView",image);
        auto *crop=new ImageView;crop->setAvatarCropEnabled(true);crop->setImage(image->image());crop->setMinimumSize(200,200);sample(flow,"ImageView / Avatar crop",crop);
        sample(flow,text(u"可选文字 / SelectableLabel"),new SelectableLabel(text(u"选择文字并复制"),gallery));
        auto *markdown=new MarkdownView;markdown->setMarkdownText(text(u"### MarkdownView\n\n**粗体** · *斜体* · `code`\n\n- 列表项目\n- 第二项"));markdown->setFitToContent(true);
        sample(flow,text(u"富文本 / MarkdownView"),markdown);
        auto *notes=new ReleaseNotesView;notes->setMarkdownText(text(u"## v1.0\n\n- 组件示例\n\n## v0.9\n\n- 历史内容"));notes->setFitToContent(true);
        sample(flow,text(u"可折叠文档 / ReleaseNotesView"),notes);
        auto *pageTitle=new PageTitle(text(u"标题示例"));pageTitle->setProperty("catalogVariant","page-title");sample(flow,text(u"页面标题 / PageTitle · page-title"),pageTitle);
        auto *brandTitle=new PageTitle("Brand",nullptr,PageTitle::Brand);brandTitle->setProperty("catalogVariant","brand-title");sample(flow,text(u"品牌标题 / PageTitle · brand-title"),brandTitle);
        auto *sectionTitle=new PageTitle(text(u"分区示例"),nullptr,PageTitle::Section);sectionTitle->setProperty("catalogVariant","section-title");sample(flow,text(u"分区标题 / PageTitle · section-title"),sectionTitle);
    }else if(index==6){
        const auto product=QString::fromLatin1(ApplicationInfo::product);
        auto *pathModel = new FileModel(m_content); const auto directory = pathModel->addFolder(product);
        auto *pathProjection = new FileHierarchy(pathModel,m_content); auto *pathBar = new PathBar(gallery);
        pathBar->setPath(pathProjection,{pathProjection->indexForId(directory,0)},product);
        pathBar->setAddress("/"+product);
        sample(flow,text(u"路径导航与拖放 / PathBar"),pathBar);
        const QStringList names={"Toolbar","Table","Settings"};
        const QStringList uses={text(u"工具栏容器"),text(u"表格容器"),text(u"设置分组容器")};
        for(int kind=0;kind<3;++kind){
            auto *surface=new Surface(static_cast<Surface::Kind>(kind));
            auto *layout=surface->contentLayout();
            if(!layout){
                layout=new QVBoxLayout(surface);
                const auto refresh=[surface,layout]{
                    const int inset=Theme::dp(8);
                    layout->setContentsMargins(inset,inset,inset,inset+surface->shadowInset());
                };
                connect(Theme::notifier(),&Theme::Notifier::scaleChanged,surface,refresh);refresh();
            }
            if(kind==0){
                auto *commands=new QWidget(surface);auto *row=new WrapLayout(commands,WrapLayout::Purpose::Commands);
                row->addWidget(button(commands,text(u"分享"),"share",ActionButton::Appearance::Plain));
                row->addWidget(button(commands,text(u"下载"),"download",ActionButton::Appearance::Plain));
                layout->addWidget(commands);
            }else if(kind==1){
                layout->addWidget(label(text(u"名称                    大小"),surface));
                layout->addWidget(new Separator(Qt::Horizontal,surface));
                layout->addWidget(label(text(u"示例文件              24 KB"),surface));
            }else{
                layout->addWidget(new CheckBox(text(u"启用示例"),surface));
                auto *field=new TextInput(surface);field->setPlaceholderText(text(u"设置值"));layout->addWidget(field);
            }
            sample(flow,uses[kind]+" / Surface · "+names[kind],surface);
        }
        auto *defaultCard=new Surface(Surface::Kind::Settings);defaultCard->setProperty("catalogVariant","surface-default");defaultCard->contentLayout()->addWidget(label(QStringLiteral("Default card"),defaultCard));sample(flow,"Surface / Default",defaultCard);
        auto *interactiveCard=new Surface(Surface::Kind::Settings);interactiveCard->setProperty("catalogVariant","surface-interactive");interactiveCard->setInteractive(true);interactiveCard->contentLayout()->addWidget(label(QStringLiteral("Hover card"),interactiveCard));sample(flow,"Surface / Interactive",interactiveCard);
        auto *perspectiveCard=new Surface(Surface::Kind::Settings);perspectiveCard->setProperty("catalogVariant","surface-perspective");perspectiveCard->setInteractive(true);perspectiveCard->setPerspectiveEnabled(true);perspectiveCard->contentLayout()->addWidget(label(QStringLiteral("Perspective card"),perspectiveCard));sample(flow,"Surface / Perspective",perspectiveCard);
        auto *divided=new QWidget;auto *parts=new QVBoxLayout(divided);parts->setContentsMargins(0,0,0,0);
        parts->addWidget(label(text(u"上方内容"),divided));parts->addWidget(new Separator(Qt::Horizontal,divided));
        parts->addWidget(label(text(u"下方内容"),divided));
        sample(flow,text(u"水平分隔线 / Separator"),divided);
        auto *navigation=new SideNavigation;navigation->setCollapsed(false);
        sample(flow,text(u"侧边导航 / SideNavigation"),navigation);
        auto *splitNavigation=new SideNavigation;splitNavigation->setCollapsed(true);
        auto *splitter=new NavigationSplitter(splitNavigation,new QWidget);splitter->setMinimumHeight(Theme::dp(180));
        sample(flow,text(u"导航分栏 / NavigationSplitter"),splitter);
        auto *bar=new TitleMenuBar;auto *action=new QAction(text(u"菜单项"),bar);
        bar->addMenu("library",text(u"菜单示例"),{action});sample(flow,text(u"标题菜单 / TitleMenuBar"),bar);
        sample(flow,"StatusBadge / Online",new StatusBadge(QStringLiteral("Online"),StatusBadge::State::Online));
        sample(flow,"StatusBadge / Offline",new StatusBadge(QStringLiteral("Offline"),StatusBadge::State::Offline));
        auto *statusCount=new StatusBadge(QStringLiteral("2"),StatusBadge::State::Online);statusCount->setCompact(true);sample(flow,"StatusBadge / Compact count",statusCount);
        auto *tabs=new TitleTabBar;tabs->setTabs({"Documents","Pictures","Projects"},0);
        connect(tabs,&TitleTabBar::currentChanged,tabs,[tabs](int current){tabs->setTabs({"Documents","Pictures","Projects"},current);});
        sample(flow,"TitleTabBar",tabs);
    }else if(index==7){
        auto *model=new FileModel(m_content);
        const auto folder = model->addFolder(QString::fromLatin1(ApplicationInfo::product));
        FileEntry child{"README.md", "Just now", {}, 256, false}; child.parentId = folder; model->append(child);
        auto *table=new FileTable(model,gallery);table->selectSourceRow(0);
        const auto refresh=[table]{table->setMinimumHeight(Theme::dp(220));};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,table,refresh);refresh();
        column->insertWidget(0,label(text(u"文件表格与圆形行选择 / FileTable · FileDelegate · SelectionBand"),m_content));
        column->insertWidget(1,table);
        auto *cells=new QStandardItemModel(m_content);cells->setHorizontalHeaderLabels({"Name","Type"});
        for(int i=0;i<2;++i)cells->setHeaderData(i,Qt::Horizontal,FileModel::Modified,FileModel::ColumnKindRole);
        auto *nameCell=new QStandardItem("Example");auto *choiceCell=new QStandardItem("A");
        nameCell->setData(253,FileDelegate::EditorMaxLengthRole);choiceCell->setData(QStringList{"A","AAAA","CNAME"},FileDelegate::EditorOptionsRole);
        for(auto *item:{nameCell,choiceCell})item->setData(FileModel::Modified,FileModel::ColumnKindRole);
        cells->appendRow({nameCell,choiceCell});auto *editable=new FileTable(cells,gallery);editable->setSortingEnabled(false);editable->setEditTriggers(QAbstractItemView::DoubleClicked|QAbstractItemView::EditKeyPressed);editable->setProperty("catalogVariant","table-inline-add");editable->setMinimumHeight(Theme::dp(220));
        auto *addCell=new QAction("Add",editable);editable->setAddAction(addCell);
        connect(addCell,&QAction::triggered,cells,[cells,editable]{auto *name=new QStandardItem("*");name->setData(253,FileDelegate::EditorMaxLengthRole);name->setData(FileModel::Modified,FileModel::ColumnKindRole);auto *type=new QStandardItem("A");type->setData(QStringList{"A","AAAA","CNAME"},FileDelegate::EditorOptionsRole);type->setData(FileModel::Modified,FileModel::ColumnKindRole);cells->appendRow({name,type});editable->selectSourceRow(cells->rowCount()-1);editable->edit(editable->currentIndex());});
        column->insertWidget(2,editable);
        auto *commandModel=new QStandardItemModel(m_content);commandModel->setHorizontalHeaderLabels({"Name","Status","Commands"});
        for(int i=0;i<4;++i){auto *identity=new QStandardItem;identity->setData(QString::number(i),Qt::UserRole);identity->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);commandModel->appendRow({new QStandardItem("Record "+QString::number(i+1)),new QStandardItem("Ready"),identity});}
        commandModel->setHeaderData(0,Qt::Horizontal,.3,FileModel::ColumnWeightRole);commandModel->setHeaderData(1,Qt::Horizontal,.2,FileModel::ColumnWeightRole);commandModel->setHeaderData(2,Qt::Horizontal,.5,FileModel::ColumnWeightRole);
        auto *commandTable=new FileTable(commandModel,m_content);commandTable->setPresentation(FileTable::Presentation::CardList);commandTable->setMinimumHeight(Theme::dp(220));commandTable->setProperty("catalogVariant","table-row-commands");commandTable->setProperty("catalogPresentation","table-card-list");
        commandTable->setRowCommands(2,[commandModel](const QModelIndex &index,QWidget *parent){
            const auto id=index.data(Qt::UserRole).toString();auto *row=new QWidget(parent);auto *commands=new WrapLayout(row,WrapLayout::Purpose::Commands);
            auto *edit=new QAction("Edit",row);auto *remove=new QAction("Delete",row);
            commands->addWidget(new ActionButton(edit,"settings",0,row));
            auto *deletion=new ActionButton(remove,"trash",0,row,ActionButton::Appearance::Danger);deletion->setConfirmationText("Confirm deletion");commands->addWidget(deletion);
            const auto find=[commandModel,id]{for(int row=0;row<commandModel->rowCount();++row)if(commandModel->index(row,2).data(Qt::UserRole).toString()==id)return row;return -1;};
            connect(edit,&QAction::triggered,row,[commandModel,find]{const int row=find();if(row>=0)commandModel->setData(commandModel->index(row,1),"Edited");});
            connect(remove,&QAction::triggered,row,[commandModel,find]{const int row=find();if(row>=0)commandModel->removeRow(row);});return row;
        });
        column->insertWidget(3,label(QStringLiteral("FileTable / Card list with visible row commands"),m_content));column->insertWidget(4,commandTable);
        auto *projection = new FileHierarchy(model, m_content);
        auto *tree = new FileTree(projection, m_content);
        auto *tiles = new FileTiles(projection, m_content);
        auto *browser = new FileBrowser(model, m_content);
        int slot = 5;
        for (const auto &entry : QList<QPair<QString,QWidget *>>{
                 {text(u"树状列表 / FileTree"),tree}, {text(u"平铺视图 / FileTiles"),tiles},
                 {text(u"文件浏览组合 / FileBrowser"),browser}}) {
            column->insertWidget(slot++,label(entry.first,m_content)); column->insertWidget(slot++,entry.second);
        }
        const auto metrics = [tree,tiles,browser] {
            tree->setMinimumHeight(Theme::dp(200)); tiles->setMinimumHeight(Theme::dp(240)); browser->setMinimumHeight(Theme::dp(430));
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,browser,metrics);metrics();
        gallery->hide();
    }else if(index==8){
        auto *view=new IconGallery(m_content);view->setObjectName("libraryIcons");view->setAccessibleName("IconGallery");
        column->insertWidget(0,view,1);gallery->hide();
    }
    m_content->show();
    emit contentReplaced();
}
