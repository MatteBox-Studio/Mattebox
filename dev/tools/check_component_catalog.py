"""Every public control API must have a real catalogue demonstration or carrier."""
import json
import re
from pathlib import Path

# Explicit user-requested removals, not a general opt-out for future controls.
PAGE_COMPOSITES = {
    "StarfieldWidget": "windows/template_window.cpp",
    'DeveloperSettings': 'pages/layout_settings_page.cpp',
    'ProxySettingsCard': 'pages/layout_settings_page.cpp',
    'TitleBarSettings': 'pages/layout_settings_page.cpp',
    'TitleStatus': 'windows/template_window.cpp',
    'UpdateCard': 'pages/about_page.cpp',
}
REQUIRED_VARIANTS = {'ColorPalettePopup': {'palette-with-presets'},'EntrySlide': {'entry-slide'},'ActionButton': {'icon-text-plain','icon-text-primary','icon-text-outline','icon-text-border-only','icon-text-danger','selection-clear','hover-label-reveal','inline-confirmation','outline-only','two-line-trailing-command','secondary-secret-text','multiple-trailing-commands'},'FileTable': {'table-inline-add','table-row-commands','table-card-list'},'TextInput': {'trailing-settings','local-file-drop'},
    'AppMenu': {'menu-commands','menu-paired-commands','menu-form','menu-reorderable-commands'},'MenuList': {'menu-check-list','menu-trailing-commands','menu-retained-selection','menu-transient-selection','menu-context-target'},
    'VersionHistoryMenu': {'menu-history'},'FileBookmarksMenu': {'menu-bookmark-tree'},'NoticeTip': {'notice-attention','notice-informational-persistent'},
    'CheckBox': {'square-checked','square-unchecked','square-disabled','circle-checked','circle-unchecked','circle-disabled'},'PageTitle': {'page-title','brand-title','section-title'},'Surface': {'surface-default','surface-interactive','surface-perspective'},'TaskProgress': {'progress-standard','progress-thin'}}


def violations(root):
    controls = root / 'ui_runtime/cpp/ui/controls'
    manifest = root / 'dev/config/component_catalog.json'
    if not manifest.is_file():
        return ['Missing mandatory public component catalogue matrix']
    try:
        matrix = json.loads(manifest.read_text(encoding='utf-8'))
        rows = matrix['components']
        assert matrix['version'] == 1 and isinstance(rows, list)
        baseline = json.loads((root / 'dev/config/component_owner_baseline.json').read_text(encoding='utf-8'))
        assert isinstance(baseline, list) and all(isinstance(api, str) for api in baseline)
    except (OSError, ValueError, KeyError, AssertionError):
        return ['Invalid public component catalogue matrix']
    page = root / 'ui_runtime/cpp/ui/pages/component_library_page.cpp'
    source = page.read_text(encoding='utf-8') if page.exists() else ''
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    boundaries = list(re.finditer(r'\bif\s*\(index\s*==\s*(\d+)\)', source))
    categories = {int(match[1]): source[match.end():boundaries[index+1].start() if index+1<len(boundaries) else len(source)]
                  for index, match in enumerate(boundaries)}
    errors = []
    headers = {p.relative_to(controls).as_posix(): p for p in controls.rglob('*') if p.suffix in {'.h', '.hpp'}}
    indexed = {}
    apis = {}
    for row in rows:
        if not isinstance(row, dict) or not isinstance(row.get('header'), str) or not isinstance(row.get('api'), str):
            errors.append('Malformed catalogue row'); continue
        header, api = row['header'], row['api']
        if header in indexed or api in apis:
            errors.append('Duplicate catalogue ownership: ' + api)
        indexed[header] = row; apis[api] = row
        if api not in baseline:
            review = row.get('reuse_review', {})
            if (not isinstance(review, dict) or not isinstance(review.get('reviewed'), list)
                    or not review['reviewed'] or any(not isinstance(name, str) or not name for name in review['reviewed'])
                    or not isinstance(review.get('missing_capability'), str) or not review['missing_capability'].strip()
                    or not isinstance(review.get('matrix'), str) or not review['matrix'].strip()):
                errors.append(api + ': new component requires existing-owner review, missing capability and acceptance matrix')
        if header not in headers:
            errors.append('Stale catalogue header: ' + header); continue
        body = headers[header].read_text(encoding='utf-8')
        declared = [match[1] for match in re.finditer(r'\bclass\s+(\w+)(?:\s+final)?\s*(?::[^;{]+)?\{', body)
                    if not re.search(r'\benum\s+$', body[:match.start()])]
        declared += re.findall(r'\bstruct\s+(\w+)\s*:\s*public\s+\w+', body)
        if declared and declared != [api]:
            errors.append(header + ': every new public class needs its own catalogue ownership')
        if 'category' in row:
            use = row.get('use', '')
            group = categories.get(row['category'], '')
            labels = re.findall(r'"([^"\n]*)"', group)
            if not group or not use or use not in source or not any(api in label for label in labels):
                errors.append(api + ': missing real catalogue construction/category/name')
            variants=row.get('variants',[])
            if not REQUIRED_VARIANTS.get(api,set()).issubset(set(variants)) or any('"'+variant+'"' not in group for variant in variants):
                errors.append(api + ': missing registered catalogue variant')
        elif 'host' in row:
            host = row['host']
            if PAGE_COMPOSITES.get(api) != host or not row.get('reason'):
                errors.append(api + ': unapproved catalogue exclusion')
            else:
                entry = root / 'ui_runtime/cpp/ui' / host
                if not entry.is_file() or not row.get('use') or row['use'] not in entry.read_text(encoding='utf-8'):
                    errors.append(api + ': approved composite must retain its real production entry')
        else:
            if not row.get('reason') or not row.get('carrier'):
                errors.append(api + ': missing carrier and ownership rationale')
            # A visible widget cannot declare itself internal infrastructure.
            base = re.search(r':\s*public\s+(\w+)', body)
            if base and base[1] not in {'QObject', 'QLayout', 'QProxyStyle'} and (api,row.get('carrier'))!=('ColorWheel','ColorPalettePopup'):
                errors.append(api + ': visible widgets require their own catalogue demo')
    for header in sorted(set(headers) - set(indexed)):
        errors.append(header + ': public component missing from catalogue matrix')
    for row in rows:
        review = row.get('reuse_review', {}) if isinstance(row, dict) else {}
        if isinstance(review, dict) and isinstance(review.get('reviewed'), list):
            for name in review['reviewed']:
                if name not in apis or name == row.get('api'):
                    errors.append(row.get('api', '?') + ': reviewed owner must name another registered component')
            if row.get('api') not in baseline and isinstance(review.get('matrix'), str) and review['matrix'].strip():
                matrix_file = root / 'dev/docs/window_migration_matrix.md'
                if not matrix_file.is_file() or review['matrix'] not in matrix_file.read_text(encoding='utf-8'):
                    errors.append(row.get('api', '?') + ': acceptance matrix reference must exist in the migration matrix')
    for row in rows:
        if isinstance(row, dict) and 'carrier' in row:
            carrier = apis.get(row['carrier'], {})
            if 'category' not in carrier and carrier.get('host') != PAGE_COMPOSITES.get(row['carrier'], ''):
                errors.append(row.get('api', '?') + ': carrier must be a demonstrated public component')
    return errors


if __name__ == '__main__':
    errors = violations(Path(__file__).resolve().parents[2])
    if errors:
        raise SystemExit('\n'.join(errors))
    print('Public component catalogue matrix verified')
