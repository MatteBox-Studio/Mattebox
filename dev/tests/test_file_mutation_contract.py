from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from check_file_mutation_contract import ENTRIES,body,read_sources,violations

class FileMutationContractTests(unittest.TestCase):
    def setUp(self):self.sources=read_sources(Path(__file__).resolve().parents[2])
    def test_current_owners_pass(self):self.assertEqual(violations(self.sources),[])
    def test_conflicting_mutations_cannot_bypass_order_or_lane_limits(self):
        for token in ('mutationConflict(candidate.writes,active.writes)', 'mutationConflict(candidate.writes,active.reads)',
                      'mutationConflict(candidate.reads,active.writes)', 'mutationConflict(candidate.writes,waiting.writes)',
                      'mutationConflict(candidate.writes,waiting.reads)', 'mutationConflict(candidate.reads,waiting.writes)',
                      'local+network>=3', 'count>=2', 'if(active.started)', 'active->started=true',
                      'm_activeMutations[id].started=true', 'DirectoryMonitor::prepareMutation(writes'):
            changed=dict(self.sources);changed['file_operations.cpp']=changed['file_operations.cpp'].replace(token,'removed')
            self.assertTrue(any('mutation admission' in error for error in violations(changed)),token)
    def test_same_directory_reload_cannot_replace_active_receipt(self):
        changed=dict(self.sources);changed['local_files.cpp']=changed['local_files.cpp'].replace('m_activeReloads.contains(key)||m_locations.contains(key)||active>=','false||m_locations.contains(key)||active>=')
        self.assertTrue(any('same-directory receipt' in error for error in violations(changed)))
    def test_every_mutating_entry_rejects_direct_worker_dispatch(self):
        for filename,names in ENTRIES.items():
            for name in names:
                with self.subTest(entry=name):
                    changed=dict(self.sources);scope=body(changed[filename],'FileOperations::'+name)
                    self.assertIn('runMutation(',scope)
                    # Strip comments before replacing so the test mutates the
                    # actual dispatch in the specific function, not another job.
                    signature='FileOperations::'+name+'('
                    at=changed[filename].index(signature);dispatch=changed[filename].index('runMutation(',at)
                    changed[filename]=changed[filename][:dispatch]+changed[filename][dispatch:].replace('runMutation(','m_pool.start(',1)
                    self.assertTrue(any('::'+name+':' in error for error in violations(changed)))

    def test_shared_root_native_ownership_cannot_be_bypassed(self):
        for token in ('ReadDirectoryChangesW','FILE_FLAG_OVERLAPPED','CancelIoEx','MAXIMUM_WAIT_OBJECTS','queued.exchange(true)','Source::open(subscription->root,unsupported)','error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED','lastAdmissionUnsupported'):
            sources=dict(self.sources);sources['directory_events_windows.cpp']=sources['directory_events_windows.cpp'].replace(token,'removed')
            self.assertTrue(violations(sources),token)
        sources=dict(self.sources);sources['directory_events_windows.cpp']+='\nFindFirstChangeNotificationW;'
        self.assertTrue(violations(sources))
    def test_unsupported_directory_fallback_remains_bounded_and_scoped(self):
        changed=dict(self.sources);changed['directory_events.cpp']=changed['directory_events.cpp'].replace('errno==ENOSYS||errno==EOPNOTSUPP','false')
        self.assertTrue(any('unsupported Linux notifications' in error for error in violations(changed)))
        for token in ('m_jobs.size()<2','fingerprintDirectory(','m_timer->start(2000)','m_signatures','m_generation','job->store(true)'):
            changed=dict(self.sources);changed['directory_fallback.cpp']=changed['directory_fallback.cpp'].replace(token,'removed')
            self.assertTrue(any('DirectoryFallback:' in error for error in violations(changed)),token)
        for token in ('unsupportedPaths()','m_fallbackVisible','m_location','m_expandedDirectories','FileLocations::usesNetworkPathLane(', 'RuntimeLog::ownsPath('):
            changed=dict(self.sources);start=changed['local_files.cpp'].index('QStringList LocalFiles::fallbackPaths(');end=changed['local_files.cpp'].index('\n}',start)
            changed['local_files.cpp']=changed['local_files.cpp'][:start]+changed['local_files.cpp'][start:end].replace(token,'removed')+changed['local_files.cpp'][end:]
            self.assertTrue(any('fallback must be limited' in error for error in violations(changed)),token)
        for token in ('fingerprintOutstanding.fetch_add(1)>=16','speculativeNetworkPathWorkers()','readOnlySessionCall(','cancel->load()'):
            changed=dict(self.sources);source=changed['file_shell_commands.cpp'];start=source.index('FileShellCommands::fingerprintDirectory(');end=source.index('\n}',start)
            changed['file_shell_commands.cpp']=source[:start]+source[start:end].replace(token,'removed')+source[end:]
            self.assertTrue(any('fingerprint admission' in error for error in violations(changed)),token)
    def test_metadata_and_nonblocking_contracts_cannot_be_removed(self):
        for filename,token in [('directory_events_windows.cpp','FILE_NOTIFY_CHANGE_LAST_WRITE'),('directory_events.cpp','IN_CLOSE_WRITE'),('directory_monitor.cpp','DirectoryEvents')]:
            changed=dict(self.sources);changed[filename]=changed[filename].replace(token,'removed')
            self.assertTrue(violations(changed))
        changed=dict(self.sources);changed['directory_monitor.cpp']+='\nQt::BlockingQueuedConnection;'
        self.assertTrue(violations(changed))
    def test_directory_mutations_reject_whole_model_or_view_resets(self):
        for entry in ('applyDirectory','renameCachedEntry'):
            changed=dict(self.sources);source=changed['file_directory_model.cpp']
            start=source.index('{',source.index('FileDirectoryModel::'+entry+'('))
            changed['file_directory_model.cpp']=source[:start+1]+'beginResetModel();'+source[start+1:]
            self.assertTrue(any('incremental row identity' in error for error in violations(changed)))
        changed=dict(self.sources);source=changed['file_browser.cpp']
        start=source.index('connect(m_local,&LocalFiles::fileRenamed,');end=source.index('\n    });',start)
        changed['file_browser.cpp']=source[:end]+'\n      queueRefresh();'+source[end:]
        self.assertTrue(any('whole-view refresh' in error for error in violations(changed)))
    def test_request_retirement_cannot_leave_the_model_permanently_pending(self):
        changed=dict(self.sources);source=changed['local_files.cpp']
        start=source.index('void LocalFiles::retireLocation(');end=source.index('\n}',start)
        changed['local_files.cpp']=source[:start]+source[start:end].replace('clearDirectoryPending(', 'omitPendingRelease(')+source[end:]
        self.assertTrue(any('model pending state' in error for error in violations(changed)))
        for entry in ('releaseUnreferencedDirectories','cancelLocationPreparation'):
            changed=dict(self.sources);source=changed['local_files.cpp'];start=source.index('void LocalFiles::'+entry+'(');end=source.index('\n}',start)
            changed['local_files.cpp']=source[:start]+source[start:end].replace('retireLocation(', 'unownedCancellation(')+source[end:]
            self.assertTrue(any('LocalFiles::'+entry+':' in error for error in violations(changed)))
    def test_parent_notifications_cannot_trigger_directory_enumeration(self):
        changed=dict(self.sources);source=changed['local_files.cpp'];start=source.index('void LocalFiles::checkLocation(');end=source.index('\n}',start)
        changed['local_files.cpp']=source[:start]+source[start:end].replace('FileShellCommands::inspectEntry(', 'queueReload(')+source[end:]
        self.assertTrue(any('parent notifications' in error for error in violations(changed)))
    def test_settling_a_subscription_cannot_unconditionally_reload_the_root(self):
        changed=dict(self.sources);source=changed['local_files.cpp'];start=source.index('connect(m_locationWatcher,&DirectoryMonitor::settled,');end=source.index('\n    });',start)
        changed['local_files.cpp']=source[:end]+'\n      queueReload(m_location,false);'+source[end:]
        self.assertTrue(any('newly registered native handles' in error for error in violations(changed)))

    def test_native_loss_cannot_keep_a_stale_registration_token(self):
        changed=dict(self.sources)
        changed['directory_monitor.cpp']=changed['directory_monitor.cpp'].replace('m_registrationTokens.remove(path)','retainStaleRegistration(path)')
        self.assertTrue(any('native subscription loss' in error for error in violations(changed)))
    def test_retired_root_cannot_remove_a_replacement_root(self):
        changed=dict(self.sources)
        changed['directory_events_windows.cpp']=changed['directory_events_windows.cpp'].replace('sources.value(source->root)!=source','!sources.contains(source->root)')
        self.assertTrue(any('retired native or logical' in error for error in violations(changed)))
    def test_retired_loss_receipt_cannot_remove_a_new_same_path_subscription(self):
        changed=dict(self.sources)
        changed['directory_events_windows.cpp']=changed['directory_events_windows.cpp'].replace('m_state->paths.value(path)!=current','false')
        self.assertTrue(any('retired native or logical' in error for error in violations(changed)))

    def test_transfers_cannot_restore_a_private_copy_engine(self):
        changed=dict(self.sources)
        changed['file_operations.cpp']=changed['file_operations.cpp'].replace('NativeFileOperations::transfer(', 'perform(')
        self.assertTrue(any('public transfers must delegate' in error for error in violations(changed)))
    def test_native_transfer_must_observe_system_cancellation(self):
        changed=dict(self.sources)
        changed['native_file_operations.cpp']=changed['native_file_operations.cpp'].replace('GetAnyOperationsAborted(', 'omitNativeCancellation(')
        self.assertTrue(any('system-owned operation' in error for error in violations(changed)))

    def test_browser_cannot_restore_custom_transfer_dialogs(self):
        for token in ('LocalFiles::transferConflict','FileOperations::transferProgress','resolveTransferConflict('):
            changed=dict(self.sources);changed['file_browser.cpp']+='\n'+token
            self.assertTrue(any('exclusively to the native service' in error for error in violations(changed)))

if __name__=='__main__':unittest.main()
