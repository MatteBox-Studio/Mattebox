#pragma once
#include <QObject>
#include <QPointer>
#include <QRect>
#include <functional>
#include "runtime/file_archive.h"
#include "pointer_input.h"
class FileBrowser;
class QWidget;
class ActionButton;
class MarkdownView;
class ImageView;
class QVariantAnimation;
class FileImagePreviewSession;

// Shared browser overlay controller; no second file view or retained editor.
class FileDocumentPreview final:public QObject {
    Q_OBJECT
public:
    using ArchiveRequest=std::function<bool(const QString &,FileArchive::Request *)>;
    explicit FileDocumentPreview(FileBrowser *,QWidget *footer,ArchiveRequest archiveRequest={});
    ~FileDocumentPreview()override;
    void setExpanded(bool expanded);
    void togglePath(const QString &path);
    bool expanded()const{return m_expanded;}
    void setRightDocked(bool right);
    bool rightDocked()const{return m_right;}
    void setLocked(bool locked);
    bool locked()const{return m_locked;}
    QString displayedPath()const{return m_path;}
    QRect visibleBoundsFor(const QWidget *target)const;
    QWidget *footerSlot()const{return m_footerSlot;}
    void updateSelection();
signals:
    void stateChanged();
protected:
    bool eventFilter(QObject *,QEvent *)override;
private:
    void createContent();
    void retireContent(bool deferSurface=false);
    void loadSelection();
    void requestImageDetail(int side);
    void requestImageRegion(const QRect &region,int side,const QPoint &focus);
    void updateGeometry(bool animate=false);
    void layoutContent();
    void resumeContentLayout();
    void endResize(bool commit,bool settle=true);
    void placeCommands();
    void installContent(QWidget *);
    void ensureText();
    QWidget *contentViewport()const;
    void refreshImageNavigation();
    void navigateImage(int direction);
    QRect contentBounds()const;
    QWidget *overlayHost()const;
    QRect expandedGeometry()const;
    void restorePlacement();
    bool independentWindow()const;
    FileBrowser *m_browser;
    ArchiveRequest m_archiveRequest;
    QWidget *m_footer;
    QWidget *m_footerSlot;
    QPointer<ActionButton> m_toggle,m_relocate;
    QPointer<ActionButton> m_lock,m_close;
    QPointer<ActionButton> m_previous,m_next;
    QPointer<QWidget> m_surface,m_retiringSurface,m_boundary;
    QPointer<MarkdownView> m_text;
    QPointer<ImageView> m_image;
    QPointer<QWidget> m_content;
    QPointer<QVariantAnimation> m_motion;
    QPointer<QObject> m_navigationQuery;
    FileImagePreviewSession *m_imageSession=nullptr;
    QString m_path;
    QString m_textPath;
    bool m_expanded=false,m_right=true,m_locked=false,m_placementRestored=false;
    qreal m_bottomExtent=200,m_rightExtent=320;
    int m_imageDetailSide=0;
    PointerInput::DragGesture m_resize;
    qreal m_resizeStart=0;
};
