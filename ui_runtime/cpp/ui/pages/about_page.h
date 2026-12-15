#pragma once
#include <QWidget>
namespace UpdateProtocol {class UpdateController;}
class AboutPage final : public QWidget {
public:
    explicit AboutPage(QWidget *parent=nullptr,UpdateProtocol::UpdateController *controller=nullptr);
};
