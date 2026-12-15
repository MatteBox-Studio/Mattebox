"""Adversarial tests for resource design admission; not performance benchmarks."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from check_resource_contract import SCENARIOS, inventory, violations


class ResourceContractTests(unittest.TestCase):
    def fixture(self, source='QCache<QString,QImage> cache(128);'):
        temp=TemporaryDirectory();self.addCleanup(temp.cleanup);root=Path(temp.name)
        (root/'dev/config').mkdir(parents=True);(root/'dev/tests').mkdir()
        target=root/'ui_runtime/cpp/ui/fixture.cpp';target.parent.mkdir(parents=True);target.write_text(source,encoding='utf-8')
        (root/'dev/tests/owner_test.cpp').write_text('void retiresResources() {}',encoding='utf-8')
        names=('single_window_memory_contract','workspace_memory_contract')
        cmake='dev/tools/check_resource_contract.py\n'+''.join('add_test(NAME '+n+' COMMAND OwnerTests)\n' for n in names)
        cmake+='set_tests_properties(single_window_memory_contract PROPERTIES ENVIRONMENT "FRAME_MEMORY_SINGLE_WINDOW=1")\n'
        (root/'ui_runtime/cpp/CMakeLists.txt').write_text(cmake,encoding='utf-8')
        scenarios={n:{'required_evidence':['baseline, peak and retirement'],
            'selectors':['--ctest '+(names[1] if n=='concurrent_windows' else names[0])]} for n in SCENARIOS}
        row={'owner':'SharedOwner','active_budget':{'unit':'bytes','bound':'128 KiB'},
             'idle_budget':{'unit':'bytes','bound':'0 after last consumer'},'reuse':'one shared key',
             'invalidation':'source generation','retirement':'cancel and last consumer',
             'evidence':[{'file':'dev/tests/owner_test.cpp','method':'retiresResources'}],
             'inventory':inventory(source)}
        contract={'schema':1,'scenarios':scenarios,'resources':{target.relative_to(root).as_posix():row}}
        self.save(root,contract)
        return root,target,contract

    def save(self,root,contract):
        (root/'dev/config/resource_contracts.json').write_text(json.dumps(contract),encoding='utf-8')

    def test_current_repository(self):
        self.assertEqual(violations(Path(__file__).resolve().parents[2]),[])

    def test_reviewed_resource_is_admitted(self):
        root,_,_=self.fixture();self.assertEqual(violations(root),[])

    def test_new_owner_requires_review_for_each_resource_primitive(self):
        for source in ('QCache<QString,QPixmap> cache(10);','QImage retained;',
                       'new QThreadPool(owner);','new QLocalServer(owner);','new QFileDialog(owner);','CreateJobObjectW(0,0);','ComPtr<IFileDialog> dialog;','CreateDIBSection(dc,info,0,bits,0,0);',
                       'std::shared_ptr<const QImage> retained;','static const QImage asset(":/image.png");'):
            root,target,_=self.fixture();new=target.with_name('unreviewed.cpp');new.write_text(source,encoding='utf-8')
            self.assertTrue(any('owner review' in e for e in violations(root)),source)

    def test_capacity_change_is_not_silently_accepted(self):
        root,target,_=self.fixture();target.write_text('QCache<QString,QImage> cache(8192);',encoding='utf-8')
        self.assertTrue(any('budget review' in e for e in violations(root)))

    def test_multiline_capacity_change_requires_review(self):
        root,target,_=self.fixture('QCache<\nQString,QImage> cache(\n128);')
        target.write_text('QCache<\nQString,QImage> cache(\n8192);',encoding='utf-8')
        self.assertTrue(any('budget review' in e for e in violations(root)))

    def test_multiline_retained_raster_cannot_escape_review(self):
        root,target,_=self.fixture();target.with_name('new_owner.h').write_text('QImage\nretained;',encoding='utf-8')
        self.assertTrue(any('owner review' in e for e in violations(root)))

    def test_formatting_and_comments_do_not_change_the_allocation(self):
        self.assertEqual(inventory('QCache<QString,QImage> cache(128);'),
            inventory('QCache<\nQString, QImage> cache(\n/* fixed budget */128\n);'))
        self.assertEqual(inventory('const char *example="QImage retained;";'),{})
        self.assertNotEqual(inventory('static const QImage a(":/x;y.png");'),
                            inventory('static const QImage a(":/x;z.png");'))
        self.assertEqual(inventory('void receive(const QList<Job> &, std::function<void(int,QImage)>);'),{})
        self.assertIn('raster_collection',inventory('QHash<Key<T>,\nstd::shared_ptr<QImage>> images;'))

    def test_incomplete_lifetime_or_budget_review_fails(self):
        for field in ('owner','active_budget','idle_budget','reuse','retirement','invalidation','evidence'):
            root,_,data=self.fixture();next(iter(data['resources'].values())).pop(field)
            self.save(root,data);self.assertTrue(violations(root),field)

    def test_nominal_bounded_word_is_not_a_budget(self):
        root,_,data=self.fixture();next(iter(data['resources'].values()))['idle_budget']='bounded'
        self.save(root,data);self.assertTrue(violations(root))

    def test_missing_executable_evidence_fails(self):
        root,_,data=self.fixture();next(iter(data['resources'].values()))['evidence'][0]['method']='inventedMethod'
        self.save(root,data);self.assertTrue(any('executable' in e for e in violations(root)))

    def test_single_window_cannot_be_replaced_with_multi_window(self):
        root,_,data=self.fixture();data['scenarios']['single_window_churn']['selectors']=['--ctest workspace_memory_contract']
        self.save(root,data);self.assertTrue(any('substitute' in e for e in violations(root)))

    def test_build_cannot_drop_the_gate_or_single_window_mode(self):
        for token in ('dev/tools/check_resource_contract.py','FRAME_MEMORY_SINGLE_WINDOW=1'):
            root,_,_=self.fixture();path=root/'ui_runtime/cpp/CMakeLists.txt'
            path.write_text(path.read_text().replace(token,''),encoding='utf-8');self.assertTrue(violations(root))

    def test_global_clearing_cannot_masquerade_as_lifetime_repair(self):
        for source in ('QPixmapCache::clear();','QPixmapCache::setCacheLimit(1);',
                       'QFontCache::instance()->clear();','QFontCache::instance()\n ->clear();',
                       'auto *cache=QFontCache::instance();\ncache->clear();','EmptyWorkingSet(GetCurrentProcess());',
                       'SetProcessWorkingSetSize(GetCurrentProcess(),-1,-1);'):
            root,target,data=self.fixture(source)
            expected='working-set policy' if 'WorkingSet' in source else 'global cache clearing'
            self.assertTrue(any(expected in error for error in violations(root)),source)


if __name__=='__main__':unittest.main()
