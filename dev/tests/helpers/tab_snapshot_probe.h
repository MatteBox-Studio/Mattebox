#pragma once
#include "ui/models/local_file_snapshot.h"
#include "runtime/folder_tab_cache.h"

inline bool readTabSnapshot(const QString &token,const QString &directory,LocalFileSnapshot::Rows *rows){
        LocalFileSnapshotChunkDecoder decoder(directory);if(!FolderTabCache::readChunks(token,[&](const QByteArray &chunk){return decoder.append(chunk);}))return false;
        *rows=decoder.finish();return bool(*rows);
    }
inline bool tabSnapshotExists(const QString &token){return FolderTabCache::readChunks(token,[](const QByteArray &){return true;});}
