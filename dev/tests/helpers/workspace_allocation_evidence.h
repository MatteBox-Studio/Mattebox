#pragma once
#include <QVariantMap>
#include <QVariantList>
#include <QApplication>
#include <QBackingStore>
#include <QWindow>
#include <QImage>
#include <array>
#include <private/qfont_p.h>
#include <private/qfontengine_p.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#endif

// Diagnostic-only, own-process metadata. Never reads user allocation contents,
// changes heap policy, trims memory, or allocates while a native heap is locked.
inline QVariantMap workspaceAllocationEvidence(){
    QVariantMap result;
    QSet<const QObject *> objects;
    const auto collect=[&](const QObject *root){
        objects.insert(root);
        for(auto *object:root->findChildren<QObject *>())objects.insert(object);
    };
    collect(qApp);
    for(auto *window:QApplication::topLevelWidgets())collect(window);
    QVariantMap objectTypes;
    for(auto *object:objects){const auto type=QString::fromLatin1(object->metaObject()->className());
        objectTypes[type]=objectTypes.value(type).toInt()+1;}
    result.insert("objectTypes",objectTypes);
    qint64 backingBytes=0;
    for(auto *window:QApplication::topLevelWidgets()){
        if(!window->isVisible()||!window->windowHandle()||!window->windowHandle()->isExposed())continue;
        if(auto *store=window->backingStore())
            if(auto *image=dynamic_cast<QImage *>(store->paintDevice()))backingBytes+=image->sizeInBytes();
    }
    result.insert("visibleBackingBytes",backingBytes);
    QVariantList fonts;QSet<QFontEngine *> seen;
    QHash<QFontEngine *,int> engineIds;
    const auto identity=[&](QFontEngine *engine){
        if(!engineIds.contains(engine))engineIds.insert(engine,engineIds.size()+1);
        return engineIds.value(engine);
    };
    auto *cache=QFontCache::instance();
    QHash<QFontEngine *,int> idleDataReferences;
    for(const auto *data:cache->engineDataCache){
        if(data->ref.loadRelaxed()!=1)continue;
        for(auto *engine:data->engines)if(engine)++idleDataReferences[engine];
    }
    for(const auto &entry:cache->engineCache){
        auto *engine=entry.data;if(!engine||seen.contains(engine))continue;seen.insert(engine);
        auto *primary=engine->type()==QFontEngine::Multi?static_cast<QFontEngineMulti *>(engine)->engine(0):engine;
        fonts.append(QVariantMap{{"engineId",identity(engine)},{"primaryEngineId",identity(primary)},
            {"families",engine->fontDef.families},{"pixelSize",engine->fontDef.pixelSize},
            {"costBytes",int(engine->cache_cost)},{"references",engine->ref.loadRelaxed()},
            {"cacheReferences",cache->engineCacheCount.value(engine)},
            {"idleDataReferences",idleDataReferences.value(engine)},
            {"kerningCapacityBytes",qint64(engine->kerning_pairs.capacity())*sizeof(engine->kerning_pairs.at(0))},
            {"weight",int(engine->fontDef.weight)},{"style",int(engine->fontDef.style)},
            {"hinting",int(engine->fontDef.hintingPreference)},
            {"strategy",int(engine->fontDef.styleStrategy)},
            {"stretch",int(engine->fontDef.stretch)},
            {"styleName",engine->fontDef.styleName},{"engineType",int(engine->type())}});
    }
    result.insert("fontEngines",fonts);
#ifdef Q_OS_WIN
    std::array<HANDLE,128> heaps{};
    const DWORD count=GetProcessHeaps(DWORD(heaps.size()),heaps.data());
    std::array<quint64,24> bytes{},blocks{};
    DWORD walked=0,failed=0;
    for(DWORD index=0;index<qMin(count,DWORD(heaps.size()));++index){
        if(!HeapLock(heaps[index])){++failed;continue;}
        PROCESS_HEAP_ENTRY entry{};
        while(HeapWalk(heaps[index],&entry))if(entry.wFlags&PROCESS_HEAP_ENTRY_BUSY){
            size_t bucket=0;quint64 limit=16;
            while(bucket+1<bytes.size()&&entry.cbData>limit){++bucket;limit*=2;}
            bytes[bucket]+=entry.cbData;++blocks[bucket];
        }
        const auto error=GetLastError();HeapUnlock(heaps[index]);
        if(error==ERROR_NO_MORE_ITEMS)++walked;else ++failed;
    }
    QVariantList histogram;
    for(size_t index=0;index<bytes.size();++index)
        histogram.append(QVariantMap{{"upperBytes",QVariant::fromValue(quint64(16)<<index)},
            {"bytes",QVariant::fromValue(bytes[index])},{"blocks",QVariant::fromValue(blocks[index])}});
    result.insert("heapSizeHistogram",histogram);
    result.insert("walkedHeaps",int(walked));result.insert("failedHeaps",int(failed));
    int threads=0;const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot!=INVALID_HANDLE_VALUE){
        THREADENTRY32 entry{};entry.dwSize=sizeof(entry);
        if(Thread32First(snapshot,&entry))do{if(entry.th32OwnerProcessID==GetCurrentProcessId())++threads;}while(Thread32Next(snapshot,&entry));
        CloseHandle(snapshot);
    }
    result.insert("nativeThreads",threads);
#endif
    return result;
}
