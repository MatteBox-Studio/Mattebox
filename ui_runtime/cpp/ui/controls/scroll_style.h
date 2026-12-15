#pragma once
#include <QProxyStyle>
class QTreeView;
class QScrollBar;

class ScrollStyle final : public QProxyStyle {
public:
    ScrollStyle();
    static bool install();
    static QWidget *overlapInputTarget(QScrollBar *,const QPoint &global);
    static void paintMenuDropIndicator(QPainter &,const QRectF &);
    static void paintMenuScroller(QPainter &,const QRectF &,bool down);
    static QRect treeDisclosureRect(const QTreeView *,const QRect &branch);
    void polish(QWidget *) override;
    void unpolish(QWidget *) override;
    int pixelMetric(PixelMetric,const QStyleOption * =nullptr,const QWidget * =nullptr) const override;
    int styleHint(StyleHint,const QStyleOption * =nullptr,const QWidget * =nullptr,QStyleHintReturn * =nullptr) const override;
    QRect subElementRect(SubElement,const QStyleOption *,const QWidget * =nullptr) const override;
    QRect subControlRect(ComplexControl,const QStyleOptionComplex *,SubControl,const QWidget * =nullptr) const override;
    SubControl hitTestComplexControl(ComplexControl,const QStyleOptionComplex *,const QPoint &,const QWidget * =nullptr) const override;
    void drawComplexControl(ComplexControl,const QStyleOptionComplex *,QPainter *,const QWidget * =nullptr) const override;
    void drawControl(ControlElement,const QStyleOption *,QPainter *,const QWidget * =nullptr) const override;
    void drawPrimitive(PrimitiveElement,const QStyleOption *,QPainter *,const QWidget * =nullptr) const override;
};
