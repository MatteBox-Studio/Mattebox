"""Fail closed when allocation primitives change without an authored owner review.

Structural review gate, not an allocation profiler or a proof of peak memory.
Inventories are authored during development; builds never refresh them.
"""
from pathlib import Path
import hashlib
import json
import re

PATTERNS = {
    'cache': r'\bQCache\s*<',
    'raster': r'\bQ(?:Image|Pixmap)\s+\w+\s*[,;={]',
    'static_raster': r'\bstatic\s+(?:const\s+)?Q(?:Image|Pixmap)\s+\w+\s*\(\s*[\"\x27]',
    'raster_owner': r'\b(?:shared_ptr|unique_ptr)\s*<\s*(?:const\s+)?Q(?:Image|Pixmap)\s*>',
    'worker': r'\bnew\s+QThreadPool\b|\bQThreadPool\s+\w+\s*[;{]',
    'local_ipc': r'\bnew\s+QLocalServer\b',
    'native_chooser': r'\bnew\s+QFileDialog\b',
    'native_job': r'\bCreateJobObjectW\s*\(',
    'native_file_picker': r'\bComPtr\s*<\s*IFileDialog\s*>',
    'capacity': r'\b(?:setMaxThreadCount|setCacheLimit)\s*\(|\b\w*(?:ByteLimit|MemoryLimit|DiskLimit)\s*=',
    'native_pixels': r'\bCreate(?:DIBSection|CompatibleBitmap|Bitmap)\s*\(',
    'font_resolution': r'\b(?:QFontInfo\s*\(|QFontPrivate\s*::\s*get\s*\()',
}
SCENARIOS = {'cold_entry', 'single_window_churn', 'concurrent_windows',
             'exit_and_reentry', 'work_peak_and_cancel', 'cache_hit_and_invalidation'}
REVIEW_FIELDS = {'owner', 'active_budget', 'idle_budget', 'reuse', 'invalidation', 'retirement', 'evidence'}
NON_CODE = r'"(?:\\.|[^"\\])*"|\x27(?:\\.|[^\x27\\])*\x27|//[^\n]*|/\*.*?\*/'


def masked_source(source):
    def mask(match):
        text=match.group()
        if text.startswith(('//','/*')):return ''.join('\n' if c=='\n' else ' ' for c in text)
        return text[0]+' '*(len(text)-2)+text[-1]
    return re.sub(NON_CODE,mask,source,flags=re.S)


def inventory(source):
    searchable=masked_source(source)
    matches={kind:list(re.finditer(pattern,searchable)) for kind,pattern in PATTERNS.items()}
    collections=[]
    for match in re.finditer(r'\b(?:Q(?:Hash|Map|List|Vector)|std::(?:vector|map|unordered_map))\s*<',searchable):
        depth,cursor=1,match.end()
        while depth and cursor<len(searchable) and searchable[cursor]!=';':
            depth+=(searchable[cursor]=='<')-(searchable[cursor]=='>');cursor+=1
        if not depth and re.search(r'\bQ(?:Image|Pixmap)\b',searchable[match.end():cursor]):collections.append(match)
    if collections:matches['raster_collection']=collections
    result = {}
    for kind, sites in matches.items():
        statements=[]
        for match in sites:
            end=searchable.find(';',match.end())
            if end<0:end=len(source)-1
            tokens=re.findall(NON_CODE+r'|\w+|[^\s]',source[match.start():end+1],flags=re.S)
            statements.append(' '.join(token for token in tokens if not token.startswith(('//','/*'))))
        if statements:
            result[kind]={'sites':len(statements),'sha256':hashlib.sha256('\n'.join(statements).encode('utf-8')).hexdigest()}
    return result


def violations(root):
    errors = []
    try:
        contract = json.loads((root/'dev/config/resource_contracts.json').read_text(encoding='utf-8'))
        assert contract['schema'] == 1
        records, scenarios = contract['resources'], contract['scenarios']
        assert isinstance(records, dict) and isinstance(scenarios, dict)
    except (OSError, ValueError, KeyError, AssertionError, TypeError):
        return ['Missing or invalid authored resource contract']
    if set(scenarios) != SCENARIOS:
        errors.append('Resource acceptance must distinguish single-window, multi-window and retirement scenarios')
    cmake=(root/'ui_runtime/cpp/CMakeLists.txt').read_text(encoding='utf-8')
    if 'dev/tools/check_resource_contract.py' not in cmake:
        errors.append('Resource ownership gate must remain connected to the build')
    if not re.search(r'set_tests_properties\(\s*single_window_memory_contract\b[^)]*FRAME_MEMORY_SINGLE_WINDOW=1',cmake,re.S):
        errors.append('Single-window memory acceptance must execute its explicit single-window mode')
    for name, scenario in scenarios.items():
        if not isinstance(scenario, dict) or not scenario.get('required_evidence') or not scenario.get('selectors'):
            errors.append(name+': missing lifecycle evidence or executable selectors')
        for selector in scenario.get('selectors',[]):
            if not selector.startswith('--ctest ') or not re.search(r'add_test\(NAME\s+'+re.escape(selector.removeprefix('--ctest '))+r'\s',cmake):
                errors.append(name+': missing registered acceptance selector '+selector)
    for name, required in (('single_window_churn','single_window_memory_contract'),('concurrent_windows','workspace_memory_contract')):
        if '--ctest '+required not in scenarios.get(name,{}).get('selectors',[]):
            errors.append(name+': cannot substitute a different window-count scenario')
    observed = {}
    for path in (root/'ui_runtime/cpp').rglob('*'):
        if path.suffix not in {'.cpp', '.h'}:
            continue
        source = path.read_text(encoding='utf-8')
        code=masked_source(source)
        relative = path.relative_to(root).as_posix()
        sites = inventory(source)
        if sites:
            observed[relative] = sites
        if re.search(r'QPixmapCache\s*::\s*(?:clear|setCacheLimit)\s*\(|\bQFontCache\b', code):
            errors.append(relative+': global cache clearing/retuning is not a resource-lifetime repair')
        if re.search(r'\b(?:EmptyWorkingSet|SetProcessWorkingSetSize(?:Ex)?)\s*\(', code) and relative != 'ui_runtime/cpp/runtime/imported/native_lifecycle_backend.cpp':
            errors.append(relative+': working-set policy belongs only to the imported lifecycle owner')
    if observed.keys() != records.keys():
        errors.append('Resource allocation owner review required: '+', '.join(sorted(observed.keys() ^ records.keys())))
    for path, sites in observed.items():
        row = records.get(path, {})
        if row.get('inventory') != sites:
            errors.append(path+': allocation/capacity changed without resource budget review')
        if any(not row.get(field) for field in REVIEW_FIELDS):
            errors.append(path+': owner, active/idle budgets, reuse, invalidation, retirement and executable evidence are required')
        for field in ('active_budget', 'idle_budget'):
            budget = row.get(field, {})
            if not isinstance(budget, dict) or budget.get('unit') not in {'bytes', 'entries', 'demand'} or not budget.get('bound'):
                errors.append(path+': '+field+' must name a byte/entry limit or explicit demand formula')
        for evidence in row.get('evidence', []):
            file, method = evidence.get('file', ''), evidence.get('method', '')
            entry = root/file
            if not file.startswith('dev/tests/') or not entry.is_file() or not method or not re.search(r'\bvoid\s+'+re.escape(method)+r'\s*\(', entry.read_text(encoding='utf-8')):
                errors.append(path+': missing executable resource evidence '+method)
    return errors


if __name__ == '__main__':
    problems = violations(Path(__file__).resolve().parents[2])
    if problems:
        raise SystemExit('\n'.join(problems))
    print('Authored resource owners, budgets and lifecycle scenarios verified; runtime memory acceptance remains separate')
