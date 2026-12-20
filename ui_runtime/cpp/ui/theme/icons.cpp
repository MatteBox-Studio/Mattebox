#include "icons.h"
#include "../../runtime/file_types.h"
#include "theme.h"
#include "raster_icons.h"
#include "symbol_definitions.h"
#include "pixel_paint.h"
#include <QPainterPath>
#include <QDir>
#include <QCache>
#include <QIconEngine>
namespace {void archiveArtwork(QPainter &,QPointF);}
namespace {
// 时间轴运输图标共用同一套 20 单位高的画布：指向左/右的正三角（等边）
// 竖边是边长 20，横向高（中线）为 20*sqrt(3)/2，和 Fusion 播放三角比例一致。
constexpr qreal kTransportHeight=20.0;
constexpr qreal kTransportTriangleWidth=20.0*1.7320508075688772935/2.0;
constexpr qreal kTransportGap=1.4;
constexpr qreal kTransportBarWidth=2.6;
constexpr qreal kTransportBarGap=1.2;
constexpr qreal kTransportPrevWidth=2.0*kTransportTriangleWidth+kTransportGap;
constexpr qreal kTransportJumpWidth=kTransportBarWidth+kTransportBarGap+
    2.0*kTransportTriangleWidth+kTransportGap;

// Process-lifetime caches must not retain GUI resources past QApplication.
// QImage is detached from the platform/theme icon engines and is safe to
// destroy during static teardown; callers receive a short-lived QIcon.
auto &nativeMenuIconCache(){static QCache<QString,QImage> cache(2*1024*1024);return cache;}
// QPixmapIconEngine does not enlarge a small native bitmap to its requested
// slot. Paint the cropped artwork at the destination size on either menu host.
class MenuArtworkEngine final:public QIconEngine {
  QImage m_image;
public:
  explicit MenuArtworkEngine(const QImage &image):m_image(image){}
  QIconEngine *clone()const override{return new MenuArtworkEngine(m_image);}
  QPixmap pixmap(const QSize &size,QIcon::Mode mode,QIcon::State state)override{
    if(size.isEmpty())return {};
    QPixmap result(size);result.fill(Qt::transparent);
    QPainter painter(&result);paint(&painter,QRect(QPoint(),size),mode,state);return result;
  }
  void paint(QPainter *p,const QRect &rect,QIcon::Mode mode,QIcon::State)override{
    p->save();
    if(mode==QIcon::Disabled)p->setOpacity(p->opacity()*.45);
    const QSizeF size=QSizeF(m_image.size()).scaled(QSizeF(rect.size()),Qt::KeepAspectRatio);
    const QPointF topLeft=QRectF(rect).center()-QPointF(size.width()/2,size.height()/2);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->drawImage(QRectF(topLeft,size),m_image);
    p->restore();
  }
};
class GlyphIconEngine final:public QIconEngine {
  QString m_name;
  bool m_menuFit;
public:
  explicit GlyphIconEngine(QString name,bool menuFit=false):m_name(std::move(name)),m_menuFit(menuFit){}
  QIconEngine *clone()const override{return new GlyphIconEngine(m_name,m_menuFit);}
  QPixmap pixmap(const QSize &size,QIcon::Mode mode,QIcon::State state)override{
    if(size.isEmpty())return {};
    QPixmap result(size);result.fill(Qt::transparent);
    QPainter painter(&result);paint(&painter,QRect(QPoint(),size),mode,state);return result;
  }
  void paint(QPainter *p,const QRect &rect,QIcon::Mode mode,QIcon::State)override{
    if(m_name.endsWith("-artwork"))Icons::file(*p,rect,m_name=="folder-artwork",m_name=="archive-artwork"?"archive.7z":"file.txt");
    else {
      const qreal side=Theme::menuGlyphExtent(qMin(rect.width(),rect.height()));
      const auto center=QRectF(rect).center();
      const QRectF bounds=m_menuFit?QRectF(center-QPointF(side/2,side/2),QSizeF(side,side)):QRectF(rect);
      Icons::paint(*p,bounds,m_name,mode==QIcon::Disabled?Theme::disabledTextColor():Theme::text,nullptr,m_menuFit);
    }
  }
};
}
QIcon Icons::glyph(const QString &name){return name.isEmpty()?QIcon():QIcon(new GlyphIconEngine(name));}
qreal Icons::transportGlyphAspect(const QString &name){
  if(name=="transport-jump-start"||name=="transport-jump-end")
    return kTransportJumpWidth/kTransportHeight;
  if(name=="transport-prev"||name=="transport-next")
    return kTransportPrevWidth/kTransportHeight;
  if(name=="transport-reverse"||name=="transport-forward")
    return kTransportTriangleWidth/kTransportHeight;
  return 1.0;
}
qint64 Icons::nativeMenuIconCacheBytes(){return nativeMenuIconCache().totalCost();}

QIcon Icons::nativeMenuIcon(const QVariantMap &metadata){
  const auto encoded=metadata.value("icon").toString();
  if(encoded.isEmpty()){
    for(const auto &name:metadata.value("themeIcons").toStringList()){
      const auto icon=QIcon::fromTheme(name);if(icon.isNull())continue;
      const auto image=visibleArtwork(icon.pixmap(64,64).toImage());
      if(!image.isNull())return QIcon(new MenuArtworkEngine(image));
    }
    return {};
  }
  if(encoded.size()>90000)return {};
  auto &cache=nativeMenuIconCache();
  if(auto *found=cache.object(encoded))return QIcon(new MenuArtworkEngine(*found));
  const auto image=visibleArtwork(QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG"));
  if(image.isNull()||image.width()>256||image.height()>256)return {};
  cache.insert(encoded,new QImage(image),qMax(1,int(image.sizeInBytes()+encoded.size()*sizeof(QChar)+sizeof(QImage)+128)));
  return QIcon(new MenuArtworkEngine(image));
}
QIcon Icons::shellCommandIcon(const QVariantMap &metadata){
  if(metadata.value("applicationCommand").toBool()){
    const auto name=metadata.value("glyph").toString();
    return name.isEmpty()?QIcon():QIcon(new GlyphIconEngine(name,true));
  }
  if(metadata.value("openWith").toBool()&&!metadata.value("groupPath").toStringList().isEmpty())return glyph("more");
  return nativeMenuIcon(metadata);
}

QStringList Icons::names(){
  QStringList result;
  for(const auto &file:QDir(":/ui_runtime/resources/icons/ui/light").entryList({"*.png"},QDir::Files))
    result.append(file.chopped(4));
  result.append({"check","chevron","chevron-up","chevron-down","chevron-left","sort","menu","cut","rename","back","forward","up","refresh","account",
                 "folder-artwork","file-artwork","archive-artwork","archive","star-filled","paste","lock","unlock",
                 "server","import","terminal","play","pause","stop","deployment","save",
                 "transport-jump-start","transport-prev","transport-reverse","transport-forward",
                 "transport-next","transport-jump-end","transport-stop","transport-loop",
                 // MatteBox 的图标（竖工具栏 + 导航 + 动作）：Lucide 画的
                 // PNG 光栅，见 resources/icons/ui/，Icons::paint 里走
                 // RasterIcons::symbol，不再手画矢量分支。
                 "brush","trimap","eraser","lasso","marquee","eyedropper","hand","zoom","heal","frames","point"});
  result.removeDuplicates();result.sort();
  const QStringList grouped{
    "folder","folder-artwork","file","file-artwork","archive-artwork",
    "home","back","forward","up","chevron-left","chevron-right","chevron","chevron-down","refresh",
    "copy","cut","paste","link","duplicate","share","download","save","trash","rename","plus","check","sort","more","details","archive",
    "account","people","devices","server","apps","help","about",
    "settings","menu","palette","sun","moon","eye","eye-off",
    "minimize","maximize","restore","pin","pin-filled","close","close-action"};
  QStringList ordered;
  for(const auto &name:grouped)if(result.removeOne(name))ordered.append(name);
  ordered.append(result);return ordered;
}

void Icons::paint(QPainter &p, const QRectF &rect, const QString &name,
                  const QColor &color,QObject *transientOwner,bool fitMenuInk) {
  p.save();
  p.translate(rect.center());
  const qreal canvasScale=qMin(rect.width(),rect.height())/20.;
  p.scale(canvasScale,canvasScale);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(color, 1.2));
  p.setBrush(Qt::NoBrush);
  const QPointF c;
  if(name=="save"){
    p.setPen(QPen(color,1.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    QPainterPath outline;outline.moveTo(-7,-8);outline.lineTo(4,-8);outline.lineTo(7,-5);
    outline.lineTo(7,8);outline.lineTo(-7,8);outline.closeSubpath();p.drawPath(outline);
    p.drawRect(QRectF(-4,-8,7,5));p.drawRoundedRect(QRectF(-4,2,8,6),.5,.5);
  }else if(name.startsWith("transport-")){
    // 时间轴运输按钮（Fusion 面板样式）：实心三角、双箭头、竖杠和停止方块。
    p.setPen(Qt::NoPen);p.setBrush(color);
    const auto triangle=[&](QPointF a,QPointF b,QPointF c){
      QPainterPath path;path.moveTo(a);path.lineTo(b);path.lineTo(c);path.closeSubpath();p.drawPath(path);
    };
    // 所有图形的高都占满 -10..10；三角用等边比例（宽 = 高 * sqrt(3)/2），
    // 宽图标把画布横向放宽，外层按 transportGlyphAspect 设定图形宽高，
    // 这样三角各边比例和 Fusion 一致，按钮背景再在图形四周各留 5px。
    const qreal triW=kTransportTriangleWidth;
    if(name=="transport-stop"){
      p.drawRoundedRect(QRectF(-10,-10,20,20),2.0,2.0);
    }else if(name=="transport-forward"){
      triangle(QPointF(triW/2.0,0),QPointF(-triW/2.0,-10),QPointF(-triW/2.0,10));
    }else if(name=="transport-reverse"){
      triangle(QPointF(-triW/2.0,0),QPointF(triW/2.0,-10),QPointF(triW/2.0,10));
    }else if(name=="transport-prev"){
      const qreal left=-kTransportPrevWidth/2.0;
      triangle(QPointF(left,0),QPointF(left+triW,-10),QPointF(left+triW,10));
      const qreal tip=left+triW+kTransportGap;
      triangle(QPointF(tip,0),QPointF(tip+triW,-10),QPointF(tip+triW,10));
    }else if(name=="transport-next"){
      const qreal left=-kTransportPrevWidth/2.0;
      triangle(QPointF(left,-10),QPointF(left,10),QPointF(left+triW,0));
      const qreal base=left+triW+kTransportGap;
      triangle(QPointF(base,-10),QPointF(base,10),QPointF(base+triW,0));
    }else if(name=="transport-jump-start"){
      const qreal left=-kTransportJumpWidth/2.0;
      p.drawRect(QRectF(left,-10,kTransportBarWidth,20));
      const qreal tip=left+kTransportBarWidth+kTransportBarGap;
      triangle(QPointF(tip,0),QPointF(tip+triW,-10),QPointF(tip+triW,10));
      const qreal tip2=tip+triW+kTransportGap;
      triangle(QPointF(tip2,0),QPointF(tip2+triW,-10),QPointF(tip2+triW,10));
    }else if(name=="transport-jump-end"){
      const qreal right=kTransportJumpWidth/2.0;
      const qreal tip=right-kTransportBarWidth-kTransportBarGap;
      triangle(QPointF(tip,0),QPointF(tip-triW,-10),QPointF(tip-triW,10));
      const qreal tip2=tip-triW-kTransportGap;
      triangle(QPointF(tip2,0),QPointF(tip2-triW,-10),QPointF(tip2-triW,10));
      p.drawRect(QRectF(right-kTransportBarWidth,-10,kTransportBarWidth,20));
    }else if(name=="transport-loop"){
      p.setPen(QPen(color,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
      p.setBrush(Qt::NoBrush);
      p.save();p.scale(1.12,1.12);
      QPainterPath path;path.moveTo(6,-2);path.cubicTo(3,-9,-7,-6,-6,2);
      path.cubicTo(-5,7,3,8,6,3);path.moveTo(6,-7);path.lineTo(6,-2);path.lineTo(1,-2);
      p.drawPath(path);p.restore();
    }
  }else if(name=="pause"){
    // Lucide pause：两根竖条（模型管理每行下载的暂停小按钮用）。
    p.setPen(QPen(color,1.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawRoundedRect(QRectF(-6.5,-7,4.5,14),1.,1.);
    p.drawRoundedRect(QRectF(2,-7,4.5,14),1.,1.);
  }else if(name=="stop"||name=="deployment"){
    p.setPen(QPen(color,1.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    if(name=="stop")p.drawRoundedRect(QRectF(-6.5,-6.5,13,13),2.,2.);
    else{
      p.drawRoundedRect(QRectF(-7,2,14,6),1.2,1.2);p.drawEllipse(QPointF(-3.5,5),.65,.65);
      p.drawLine(QPointF(0,-8),QPointF(0,-1));p.drawLine(QPointF(-3,-4),QPointF(0,-1));p.drawLine(QPointF(0,-1),QPointF(3,-4));
    }
  }else if(name=="terminal"){
    p.setPen(QPen(color,1.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p.drawRoundedRect(QRectF(-8,-6.5,16,13),1.5,1.5);
    p.drawLine(QPointF(-4.5,-2.5),QPointF(-1.5,0));p.drawLine(QPointF(-1.5,0),QPointF(-4.5,2.5));
    p.drawLine(QPointF(1.5,3),QPointF(5,3));
  }else if(name=="server"){
    p.drawRoundedRect(QRectF(-7,-8,14,7),1.2,1.2);
    p.drawRoundedRect(QRectF(-7,1,14,7),1.2,1.2);
    p.drawEllipse(QPointF(-3.5,-4.5),.65,.65);
    p.drawEllipse(QPointF(-3.5,4.5),.65,.65);
    p.drawLine(QPointF(0,-4.5),QPointF(4,-4.5));
    p.drawLine(QPointF(0,4.5),QPointF(4,4.5));
  } else if (name == "check") {
    PixelPaint::checkGlyph(p,QRectF(-10,-10,20,20),color,PixelPaint::CheckGlyphKind::Command);
  } else if (name == "chevron" || name == "chevron-up" || name == "chevron-down" || name == "chevron-right" || name == "chevron-left") {
    PixelPaint::chevron(p,QRectF(-10,-10,20,20),name=="chevron-up"?Qt::UpArrow:name=="chevron-left"?Qt::LeftArrow:name=="chevron-right"?Qt::RightArrow:Qt::DownArrow,color);
  } else if(name=="lock"||name=="unlock"){
    p.translate(0,-1);
    p.drawRoundedRect(QRectF(-6,-1,12,9),1.5,1.5);
    QPainterPath shackle;shackle.moveTo(-4,-1);shackle.lineTo(-4,-3);
    if(name=="lock"){shackle.cubicTo(-4,-7,4,-7,4,-3);shackle.lineTo(4,-1);}
    else {
      // Prefix of the original cubic at 82% of the full shackle length.
      // Keep the same opening on the Qt 6.8 and Qt 6.11 runtimes.
      constexpr qreal t=.763,tt=t*t;
      shackle.lineTo(-4,-4);shackle.cubicTo(-4,-4-4*t,-4+8*tt,-4-8*t+4*tt,-4+8*tt*(3-2*t),-4-12*t*(1-t));
    }
    p.drawPath(shackle);p.drawLine(QPointF(0,2),QPointF(0,5));
  } else if(name=="archive"){
    p.drawRoundedRect(QRectF(-7,-6,14,14),1,1);
    p.drawLine(QPointF(-7,-2),QPointF(7,-2));
    p.drawLine(QPointF(-2,-6),QPointF(-2,4));
    for(int y=-5;y<=1;y+=3)p.drawLine(QPointF(-2,y),QPointF(1,y));
    p.drawRoundedRect(QRectF(-3,3,3,3),.5,.5);
  } else if(name=="star-filled"){
    const QPolygonF points{QPointF(0,-9),QPointF(2.6,-3),QPointF(9,-2.2),QPointF(4.2,2),QPointF(5.5,8.5),QPointF(0,5.1),QPointF(-5.5,8.5),QPointF(-4.2,2),QPointF(-9,-2.2),QPointF(-2.6,-3)};
    p.translate(0,-.8);p.setPen(QPen(color.darker(125),.6));p.setBrush(color);p.drawPolygon(points);
  } else if (name == "sort") {
    QPainterPath path;path.moveTo(-7,-6);path.lineTo(6,-6);path.moveTo(-7,0);path.lineTo(2,0);path.moveTo(-7,6);path.lineTo(-2,6);p.drawPath(path);
  } else if (name == "menu") {
    for(int y:{-5,0,5})p.drawLine(QPointF(-7,y),QPointF(7,y));
  } else if (name == "rename") {
    QPainterPath path;path.moveTo(-7,7);path.lineTo(-5,1);path.lineTo(3,-7);path.lineTo(7,-3);path.lineTo(-1,5);path.closeSubpath();
    path.moveTo(1,-5);path.lineTo(5,-1);p.drawPath(path);
  } else if (name == "paste") {
    QPainterPath board;
    board.moveTo(-3,-6);
    board.lineTo(-6,-6);
    board.lineTo(-6,8);
    board.lineTo(6,8);
    board.lineTo(6,-6);
    board.lineTo(3,-6);
    p.drawPath(board);
    p.drawRoundedRect(QRectF(-3,-8,6,4),1,1);
    p.drawLine(QPointF(-3,0),QPointF(3,0));
    p.drawLine(QPointF(-3,4),QPointF(3,4));
  } else if (name == "cut") {
    p.drawEllipse(QRectF(-7,3,5,5)); p.drawEllipse(QRectF(2,3,5,5));
    QPainterPath path; path.moveTo(-4.5,3); path.lineTo(5,-7); path.moveTo(4.5,3); path.lineTo(-5,-7); p.drawPath(path);
  } else if (name == "back" || name == "forward" || name == "up") {
    if (name == "forward") p.rotate(180);
    if (name == "up") p.rotate(90);
    QPainterPath path; path.moveTo(6,0); path.lineTo(-6,0); path.moveTo(-1,-5); path.lineTo(-6,0); path.lineTo(-1,5); p.drawPath(path);
  } else if (name == "refresh") {
    QPainterPath path; path.moveTo(6,-2); path.cubicTo(3,-9,-7,-6,-6,2); path.cubicTo(-5,7,3,8,6,3);
    path.moveTo(6,-7); path.lineTo(6,-2); path.lineTo(1,-2); p.drawPath(path);
  } else if (name == "account") {
    const qreal unit=20./32.;
    p.translate(c);p.scale(unit,unit);
    p.drawEllipse(QRectF(-15,-15,30,30));
    p.drawEllipse(QRectF(-6,-10,12,12));
    QPainterPath path;
    path.moveTo(-11,12);
    path.cubicTo(-11,-2,11,-2,11,12);
    p.drawPath(path);
  } else {
    // MatteBox 的图标不走上面手画矢量分支：见下面 else 里的光栅名表，
    // brush/trimap/eraser/lasso/marquee/eyedropper/hand/zoom/heal/
    // frames/point 等都取 resources/icons/ui/ 里的 Lucide PNG。
    if(name=="star")p.translate(0,-.8);
    // MatteBox 的 Lucide 光栅图标（见 docs/ICONS.md）：竖工具栏 11 个
    // 画笔类 + 导航 6 个 + 动作 6 个，共 23 个名。它们不在 symbols 表里
    // （symbols + symbol_assets.json 只管 Segoe 导出的那批），这里
    // 直接认名，取 resources/icons/ui/{light|dark}/<名>.png；
    // RasterIcons 会按前景色着色，所以 light/dark 是同一套文件。
    // 加新图标只改这个表 + 放两套 PNG，别再手画矢量分支。
    static const QStringList rasterIcons{
        "brush","trimap","eraser","lasso","marquee","eyedropper","hand",
        "zoom","heal","frames","point","import","play","scan",
        "wand-sparkles","paintbrush","upload","layout-template",
        "rotate-ccw","undo-2","circle-plus","circle-minus","x"};
    QString id=(name=="restore"||name=="pin"||name=="pin-filled"||name=="settings"||rasterIcons.contains(name))?name:QString("more");
    for(const auto &definition:Icons::symbols)if(name==QLatin1String(definition.id)){
      id=name;break;
    }
    const auto transform=p.deviceTransform();
    const qreal extent=qMax(QLineF(transform.map(QPointF()),transform.map(QPointF(20,0))).length(),
                           QLineF(transform.map(QPointF()),transform.map(QPointF(0,20))).length());
    const auto image=RasterIcons::symbol(id,Theme::dark,qCeil(extent),color,transientOwner,fitMenuInk);
    // Axis-aligned UI symbols are decoded at their final physical demand.
    // Snap the destination to that grid instead of filtering the raster again
    // through fractional widget/glyph transforms. Rotated artwork keeps Qt's
    // normal transformed path.
    if(transform.type()<=QTransform::TxScale&&!image.isNull()){
      bool invertible=false;const auto inverse=transform.inverted(&invertible);
      if(invertible){
        const auto center=transform.map(QPointF());
        const QRectF physical(qRound(center.x()-image.width()/2.),qRound(center.y()-image.height()/2.),image.width(),image.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform,false);
        p.drawPixmap(inverse.mapRect(physical),image,QRectF(image.rect()));
      }
    }else{
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawPixmap(QRectF(-10,-10,20,20),image,QRectF(image.rect()));
    }
  }
  p.restore();
}

bool Icons::archiveName(const QString &name){return FileTypes::archiveName(name);}

QImage Icons::visibleArtwork(const QImage &image){
  // 第 27 轮 Linux 首跑：实现挪到 frame_theme 的 RasterIcons::visibleArtwork
  //（分层：低层不能调高层），这里只转发，调用者不用改。
  return RasterIcons::visibleArtwork(image);
}
namespace {
void paintFileVector(QPainter &p,const QRectF &rect,bool folder,bool archive) {
  p.save(); p.setRenderHint(QPainter::Antialiasing); p.translate(rect.center());
  const qreal scale = qMin(rect.width(), rect.height()) / 38.; p.scale(scale, scale); p.translate(-18, -15);
  if(archive)archiveArtwork(p,{1,1});
  else if (folder) {
    p.setPen(Qt::NoPen); p.setBrush(Theme::dark ? QColor("#b77b18") : QColor("#d58a00"));
    p.drawRoundedRect(QRectF(0,0,15,13), 4,4);
    QLinearGradient fill(0,4,0,29); fill.setColorAt(0, QColor("#ffdc72")); fill.setColorAt(1, QColor("#efaf28"));
    p.setBrush(fill); p.setPen(QPen(Theme::dark ? QColor("#c8942f") : QColor("#c38b26"),.8));
    p.drawRoundedRect(QRectF(0,5,36,25),3,3);
  } else {
    QLinearGradient fill(0,0,25,32); fill.setColorAt(0, Theme::dark ? QColor("#d5e8f2") : QColor("#ffffff"));
    const QColor ink("#106ebe");
    fill.setColorAt(1, Theme::dark ? QColor("#91b7cc") : QColor("#d5e8f4"));
    p.setBrush(fill); p.setPen(QPen(ink,.8));
    QPainterPath shape; shape.moveTo(7,0); shape.lineTo(24,0); shape.lineTo(32,8); shape.lineTo(32,30);
    shape.quadTo(32,33,29,33); shape.lineTo(7,33); shape.quadTo(4,33,4,30); shape.lineTo(4,3); shape.quadTo(4,0,7,0); p.drawPath(shape);
    p.setBrush(ink); p.setPen(Qt::NoPen); QPainterPath fold; fold.moveTo(24,0); fold.lineTo(24,8); fold.lineTo(32,8); fold.closeSubpath(); p.drawPath(fold);
    p.setBrush(ink); p.drawRoundedRect(QRectF(10,15,16,2),1,1); p.drawRoundedRect(QRectF(10,21,12,2),1,1);
  }
  p.restore();
}
}
void Icons::file(QPainter &p,const QRectF &rect,bool folder,const QString &name,QObject *transientOwner){
  const bool archive=!folder&&archiveName(name);
  const auto draw=[folder,archive](QPainter &painter,const QRectF &bounds){
    paintFileVector(painter,bounds,folder,archive);
  };
  if(!RasterIcons::paintFileArtwork(p,rect,folder?1:archive?2:0,Theme::dark,draw,transientOwner))draw(p,rect);
}
void Icons::zip(QPainter &p, QPointF a) {
  p.save();
  p.translate(a);p.scale(Theme::scaleFactor(),Theme::scaleFactor());a=QPointF();
  archiveArtwork(p,a);p.restore();
}
namespace {
void archiveArtwork(QPainter &p,QPointF a){
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(QColor("#d58a00"));
  p.drawRoundedRect(QRectF(a.x(), a.y(), 14, 12), 4, 4);
  QLinearGradient gradient(a, a + QPointF(0, 27));
  gradient.setColorAt(0, QColor("#ffcf43"));
  gradient.setColorAt(1, QColor("#ffad13"));
  p.setBrush(gradient);
  p.setPen(QPen(QColor("#ca8500"), .8));
  p.drawRoundedRect(QRectF(a.x(), a.y() + 4, 34, 24), 3, 3);
  // Horizontal dark zipper and open pull, shared by every archive surface.
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(QColor("#985900"),1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
  QPainterPath pull;pull.setFillRule(Qt::OddEvenFill);
  pull.moveTo(a.x()+2.0,a.y()+14.8);
  pull.lineTo(a.x()+12.0,a.y()+13.5);
  pull.cubicTo(a+QPointF(21.1,12.2),a+QPointF(21.1,23.9),a+QPointF(12.0,22.6));
  pull.lineTo(a.x()+2.0,a.y()+21.3);
  pull.lineTo(a.x()+2.0,a.y()+19.0);pull.lineTo(a.x()+6.4,a.y()+19.0);
  pull.cubicTo(a+QPointF(8.2,19.0),a+QPointF(8.2,17.0),a+QPointF(6.4,17.0));
  pull.lineTo(a.x()+2.0,a.y()+17.0);pull.closeSubpath();
  pull.addEllipse(QRectF(a.x()+11.5,a.y()+15.0,5.8,6.1));
  p.setPen(Qt::NoPen);p.setBrush(QColor("#784000"));p.drawPath(pull);
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(QColor("#784000"),1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
  p.drawLine(a+QPointF(1.2,18.0),a+QPointF(5.5,18.0));
  for(int j=0;j<6;++j){
    const qreal x=20.0+j*2.15;
    const qreal inset=j%2?1.3:0.;
    p.drawLine(a+QPointF(x,15.7+inset),a+QPointF(x,20.7-inset));
  }
}
}
