"""Keep native directory subscriptions and mutations behind their public owners."""
from pathlib import Path
import re

ENTRIES={
    'file_operations.cpp':('runRename','runTransfer','submit'),
    'file_operations_history.cpp':('retireHistory','replayHistory'),
    'file_operations_creation.cpp':('create',),
    'file_operations_archives.cpp':('archive',),
}

def body(source,signature):
    clean=re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', '', source,flags=re.S)
    at=clean.find(signature+'(')
    if at<0:return ''
    start=clean.find('{',at)
    if start<0:return ''
    depth=0
    for end in range(start,len(clean)):
        if clean[end]=='{':depth+=1
        elif clean[end]=='}':
            depth-=1
            if depth==0:return clean[start:end+1]
    return ''

def violations(sources):
    errors=[]
    for filename,entries in ENTRIES.items():
        for entry in entries:
            scope=body(sources.get(filename,''),'FileOperations::'+entry)
            if 'runMutation(' not in scope or 'm_pool.start(' in scope:
                errors.append(filename+'::'+entry+': filesystem mutation must acquire the shared directory subscription lease')
    if 'runRename(' not in body(sources.get('file_operations.cpp',''),'FileOperations::rename'):
        errors.append('file_operations.cpp::rename: rename must delegate to the shared mutation path')
    pump=body(sources.get('file_operations.cpp',''),'FileOperations::pumpMutations')
    required=('writes=request.writes', 'DirectoryMonitor::prepareMutation(writes', 'm_activeMutations',
              'mutationConflict(candidate.writes,active.writes)', 'mutationConflict(candidate.writes,active.reads)',
              'mutationConflict(candidate.reads,active.writes)', 'mutationConflict(candidate.writes,waiting.writes)',
              'mutationConflict(candidate.writes,waiting.reads)', 'mutationConflict(candidate.reads,waiting.writes)',
              'if(active.started)', 'active->started=true', 'm_activeMutations[id].started=true',
              'local+network>=3', 'count>=2')
    if any(token not in pump for token in required) or pump.count('local+network>=3')<2 or pump.count('count>=2')<2:
        errors.append('FileOperations: mutation admission must isolate lanes and preserve conflicting operation order')
    monitor=sources.get('directory_monitor.cpp','')
    if 'DirectoryEvents' not in monitor or 'QFileSystemWatcher' in monitor:
        errors.append('DirectoryMonitor: native child metadata belongs to DirectoryEvents')
    if any(token in monitor for token in ('BlockingQueuedConnection','QTimer','waitForFinished')):
        errors.append('DirectoryMonitor: handle release must acknowledge asynchronously without GUI waits or timer retries')
    for token in ('DirectoryEvents::subscriptionLost','DirectoryWatchWorker::subscriptionLost','m_registrationTokens.remove(path)','m_admissionPending'):
        if token not in monitor:errors.append('DirectoryMonitor: native subscription loss must invalidate admission and permit an unchanged-list retry '+token)
    native=sources.get('directory_events.cpp','')+sources.get('directory_events_windows.cpp','')
    for token in ('FILE_NOTIFY_CHANGE_SIZE','FILE_NOTIFY_CHANGE_LAST_WRITE','IN_CLOSE_WRITE','IN_MODIFY'):
        if token not in native:errors.append('DirectoryEvents: missing directory-level child metadata subscription '+token)
    if 'errno==ENOSYS||errno==EOPNOTSUPP' not in sources.get('directory_events.cpp',''):
        errors.append('DirectoryEvents: explicit unsupported Linux notifications must reach the shared fallback')
    windows=sources.get('directory_events_windows.cpp','')
    for token in ('ReadDirectoryChangesW','FILE_FLAG_OVERLAPPED','CancelIoEx','MAXIMUM_WAIT_OBJECTS','queued.exchange(true)','Source::open(subscription->root,unsupported)','error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED','lastAdmissionUnsupported'):
        if token not in windows:errors.append('Windows directory roots: missing shared bounded native owner '+token)
    for token in ('sources.value(source->root)!=source','m_state->paths.value(path)!=current'):
        if token not in windows:errors.append('Windows directory roots: retired native or logical generations must not invalidate replacements '+token)
    if 'FindFirstChangeNotification' in native or 'QTimer' in windows:
        errors.append('Windows directory roots: descendant pinning or timer recovery is forbidden')
    model=sources.get('file_directory_model.cpp','')
    for entry in ('applyDirectory','renameCachedEntry'):
        scope=body(model,'FileDirectoryModel::'+entry)
        if not scope or any(token in scope for token in ('beginResetModel(', 'endResetModel(')):
            errors.append('FileDirectoryModel::'+entry+': directory receipts and mutations must preserve incremental row identity')
    browser=sources.get('file_browser.cpp','')
    if any(token in browser for token in ('LocalFiles::transferConflict','FileOperations::transferProgress','resolveTransferConflict(')):
        errors.append('FileBrowser: transfer progress and collision dialogs belong exclusively to the native service')
    start=browser.find('connect(m_local,&LocalFiles::fileRenamed,')
    end=browser.find('\n    });',start)
    if start<0 or end<0 or 'queueRefresh(' in browser[start:end]:
        errors.append('FileBrowser: native rename must not queue a whole-view refresh')
    local=sources.get('local_files.cpp','')
    fallback=sources.get('directory_fallback.cpp','')
    for token in ('m_jobs.size()<2','fingerprintDirectory(','m_timer->start(2000)','m_signatures','m_generation','job->store(true)'):
        if token not in fallback:errors.append('DirectoryFallback: unsupported-provider work must remain bounded, cancellable and change-sensitive '+token)
    for token in ('unsupportedPaths()','m_fallbackVisible','m_location','m_expandedDirectories','FileLocations::usesNetworkPathLane(', 'RuntimeLog::ownsPath('):
        if token not in body(local,'LocalFiles::fallbackPaths'):errors.append('LocalFiles: fallback must be limited to visible unsupported or remote active/expanded directories '+token)
    fingerprint=body(sources.get('file_shell_commands.cpp',''),'FileShellCommands::fingerprintDirectory')
    for token in ('fingerprintOutstanding.fetch_add(1)>=16','speculativeNetworkPathWorkers()','readOnlySessionCall(','cancel->load()'):
        if token not in fingerprint:errors.append('DirectoryFallback: fingerprint admission must use the bounded isolated speculative lane '+token)
    if 'm_activeReloads.contains(key)' not in body(local,'LocalFiles::pumpReloads'):
        errors.append('LocalFiles: a pending reload must not replace an active same-directory receipt')
    retirement=body(local,'LocalFiles::retireLocation')
    if 'clearDirectoryPending(' not in retirement:
        errors.append('LocalFiles: retiring a request must release its model pending state')
    for entry in ('releaseUnreferencedDirectories','cancelLocationPreparation'):
        if 'retireLocation(' not in body(local,'LocalFiles::'+entry):
            errors.append('LocalFiles::'+entry+': cancellation must use the shared request retirement owner')
    liveness=body(local,'LocalFiles::checkLocation')
    if 'FileShellCommands::inspectEntry(' not in liveness or 'queueReload(' in liveness:
        errors.append('LocalFiles: unrelated parent notifications must inspect path liveness without enumerating its contents')
    for token in ('PathRequestClass::Interactive','PathRequestClass::Reconciliation','canAdmitLocation(requestClass)','speculative<16','m_locations.size()>=48'):
        if token not in local:errors.append('LocalFiles: disconnected probes must reserve independent interactive and reconciliation admission '+token)
    start=local.find('connect(m_locationWatcher,&DirectoryMonitor::settled,')
    end=local.find('\n    });',start);settled=local[start:end]
    if start<0 or end<0 or 'newlySubscribedPaths(' not in settled or 'queueReload(m_location' in settled:
        errors.append('LocalFiles: subscription settlement may revalidate only newly registered native handles')
    transfer=body(sources.get('file_operations.cpp',''),'FileOperations::runTransfer')
    if ('NativeFileOperations::transfer(' not in transfer and 'NativeFileOperationHost::transfer(' not in transfer) or any(token in transfer for token in ('perform(', 'transferConflict(', 'FileTransfer', '.crf-')):
        errors.append('FileOperations: public transfers must delegate the complete native operation without custom copy, collision or backup policy')
    native=sources.get('native_file_operations.cpp','')
    for token in ('CLSID_FileOperation','CopyItem(','MoveItem(','PerformOperations(','GetAnyOperationsAborted(','FOFX_ADDUNDORECORD','Advise('):
        if token not in native:errors.append('Native transfers: missing system-owned operation contract '+token)
    if any(token in native for token in ('CopyFileEx','std::filesystem::copy','.crf-')):
        errors.append('Native transfers: a private copier/staging policy cannot replace the system service')
    operations=sources.get('file_operations.cpp','')
    for entry in ('runRename','submit'):
        scope=body(operations,'FileOperations::'+entry)
        if scope.find('reportFinished(')<0 or scope.find('notifyChangedDirectories(')<0 or scope.find('reportFinished(')>scope.find('notifyChangedDirectories('):
            errors.append('FileOperations::'+entry+': native feedback receipt must publish before asynchronous directory reconciliation')
    transfer_feedback=transfer.find('reportFinished(id,result.ok()')
    if transfer_feedback<0 or transfer.find('notifyChangedDirectories(',transfer_feedback)<0:
        errors.append('FileOperations::runTransfer: native feedback receipt must publish before asynchronous directory reconciliation')
    return errors

def read_sources(root):
    runtime=Path(root)/'ui_runtime/cpp/runtime'
    sources={name:(runtime/name).read_text(encoding='utf-8') for name in (*ENTRIES,'directory_monitor.cpp','directory_fallback.cpp','directory_events.cpp','directory_events_windows.cpp','file_shell_commands.cpp','native_file_operations.cpp')}
    ui=runtime.parent/'ui'
    for folder,name in [('models','file_directory_model.cpp'),('models','local_files.cpp'),('controls','file_browser.cpp')]:
        sources[name]=(ui/folder/name).read_text(encoding='utf-8')
    return sources

if __name__=='__main__':
    errors=violations(read_sources(Path(__file__).resolve().parents[2]))
    if errors:raise SystemExit('\n'.join(errors))
    print('Directory metadata and mutation ownership verified')
