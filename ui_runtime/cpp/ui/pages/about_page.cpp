#include "about_page.h"
#include "../controls/release_notes_view.h"
#include "../controls/page_title.h"
#include "page_edge_layout.h"
#include "../controls/update_card.h"
#include "../theme/theme.h"
#include "runtime/runtime_paths.h"
#include "generated_application_info.h"
#include <QVBoxLayout>

AboutPage::AboutPage(QWidget *parent,UpdateProtocol::UpdateController *controller):QWidget(parent) {
    setObjectName("aboutPage");setProperty("scaleManaged",true);
    auto *layout=new QVBoxLayout(this);
    auto *title=new PageTitle(QString::fromLatin1(ApplicationInfo::product),this,PageTitle::Brand);
    auto *view=new ReleaseNotesView(this);view->setObjectName("aboutChangelog");
    view->setFitToContent(true);
    if(!view->loadMarkdownFile(RuntimePaths::configFile("ChangeLog.md")))
        view->setPlainText(QString::fromUtf16(u"\u6682\u65e0\u66f4\u65b0\u65e5\u5fd7"));
    layout->addWidget(title);layout->addWidget(new UpdateCard(this,controller));
    layout->addWidget(view);layout->addStretch();
    const auto refresh=[layout] {
        layout->setContentsMargins(Theme::pageMargins());
        PageEdgeLayout::registerLayout(layout,Theme::pageMargins().left());
        layout->setSpacing(Theme::dp(Theme::controlSpacing));
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);refresh();
}
