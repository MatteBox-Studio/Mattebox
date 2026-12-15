#pragma once
#include <QTextBrowser>
class MarkdownView : public QTextBrowser {
public:
    enum class SurfaceMode:bool { Card, Embedded };
    explicit MarkdownView(QWidget *parent=nullptr,SurfaceMode mode=SurfaceMode::Card);
    virtual void setMarkdownText(const QString &text);
    void setPreviewHtml(const QString &text);
    void setPreviewPlainText(const QString &text);
    bool loadMarkdownFile(const QString &path);
    void setFitToContent(bool enabled);
    void setWheelZoomEnabled(bool enabled);
    int textZoomSteps()const{return m_zoomSteps;}
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
protected:
    bool event(QEvent *) override;
    void changeEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void paintEvent(QPaintEvent *) override;
private:
    const SurfaceMode m_surfaceMode;
    bool m_fitToContent=false;
    bool m_wheelZoom=false,m_refreshing=false,m_previewRich=false;
    int m_zoomSteps=0;
    qreal m_zoomRemainder=0;
    void refreshDocumentStyle();
    bool applyWheelZoom(qreal steps);
    void applyPreviewFormatting();
};
