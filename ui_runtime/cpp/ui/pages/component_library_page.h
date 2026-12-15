#pragma once
#include <QWidget>
#include <QStringList>
class OptionSelect;
class QVBoxLayout;

class ComponentLibraryPage final : public QWidget {
    Q_OBJECT
public:
    explicit ComponentLibraryPage(QWidget *parent=nullptr,int initialCategory=0);
    static QStringList categories();
    int currentCategory() const;
    void setCurrentCategory(int index);
signals:
    void contentReplaced();
private:
    void showCategory(int index);
    OptionSelect *m_categories;
    QVBoxLayout *m_layout;
    QWidget *m_content=nullptr;
};
