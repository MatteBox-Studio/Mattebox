#pragma once
#include "markdown_view.h"
#include <QVector>
#include <QHash>
class ActionButton;
class QTextBlock;
class ReleaseNotesView final : public MarkdownView {
public:
    enum class Scope { AllVersions, LatestVersion };
    explicit ReleaseNotesView(QWidget *parent=nullptr,Scope scope=Scope::AllVersions);
    void setMarkdownText(const QString &text) override;
    int sectionCount() const { return m_sections.size(); }
    bool sectionExpanded(int index) const;
    void toggleSection(int index);
protected:
    void mouseReleaseEvent(QMouseEvent *) override;
    void changeEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;
private:
    Scope m_scope;
    struct Section { QString title,body;bool expanded=false; };
    QVector<Section> m_sections;
    QString m_fallback;
    bool m_rendering=false;
    bool m_renderedDark=false;
    qreal m_renderedScale=-1;
    QHash<int,ActionButton *> m_headerButtons;
    void renderSections();
    void formatHeaders();
    void syncHeaderButtons();
    QRect headerButtonRect(const QTextBlock &block,int lineIndex=0) const;
    void fitHeaderInsets();
    void fitBodyTables();
    void alignHeaderDates();
};
