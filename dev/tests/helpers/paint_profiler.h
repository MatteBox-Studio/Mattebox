#pragma once
#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QMap>
#include <QPointer>
#include <functional>

class PaintProfiler final : public QApplication {
public:
    using QApplication::QApplication;
    bool measuring=false;QMap<QString,qint64> paints;QMap<QString,int> paintCounts;qint64 updateNs=0;int updateCount=0;
    std::function<void(QObject *)> afterPaint;
    std::function<void(QObject *,QEvent *,qint64)> afterDispatch;
    bool notify(QObject *object,QEvent *event) override {
        static const bool traceObjects=qEnvironmentVariableIsSet("FRAME_SIDEBAR_OBJECT_TRACE");
        if(afterDispatch&&(event->type()==QEvent::Timer||event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest||
            (traceObjects&&(event->type()==QEvent::Move||event->type()==QEvent::Show||event->type()==QEvent::Hide||event->type()==QEvent::ZOrderChange||event->type()==QEvent::ParentChange||event->type()==QEvent::ParentAboutToChange)))){
            QPointer<QObject> guard(object);QElapsedTimer timer;timer.start();const bool result=QApplication::notify(object,event);if(guard&&afterDispatch)afterDispatch(guard,event,timer.nsecsElapsed());return result;
        }
        if(measuring&&event->type()==QEvent::UpdateRequest){QElapsedTimer timer;timer.start();const bool result=QApplication::notify(object,event);updateNs+=timer.nsecsElapsed();++updateCount;return result;}
        if(event->type()!=QEvent::Paint||(!measuring&&!afterPaint))return QApplication::notify(object,event);
        const auto key=measuring?QString::fromLatin1(object->metaObject()->className())+":"+object->objectName():QString();
        QPointer<QObject> guard(object);QElapsedTimer timer;timer.start();const bool result=QApplication::notify(object,event);
        const auto elapsed=timer.nsecsElapsed();if(measuring){paints[key]+=elapsed;++paintCounts[key];}
        if(guard&&afterDispatch)afterDispatch(guard,event,elapsed);
        if(guard&&afterPaint)afterPaint(guard);return result;
    }
};

