"""Generate runtime archive limits and tool pins from the packaging facts."""
import argparse
import json
from pathlib import Path
from full_package_password import write_header

ROOT=Path(__file__).resolve().parents[2]


def generate():
    archive=json.loads((ROOT/'dev/config/full_package_archive.json').read_text(encoding='utf-8'))
    tools=json.loads((ROOT/'dev/config/archive_tools.json').read_text(encoding='utf-8'))
    lines=['// Generated from archive packaging facts.','#pragma once','#include <cstdint>',
           'namespace ArchiveContract {']
    for name in ('expanded_limit','file_limit','listing_limit','space_reserve'):
        lines.append('inline constexpr std::uint64_t '+name+' = '+str(archive[name])+'ULL;')
    for name in ('inner_suffix','note_name'):
        value=archive[name].encode('utf-8')
        lines.append('inline constexpr char '+name+'[] = "'+''.join('\\x%02x'%byte for byte in value)+'";')
    lines+=['struct Tool { const char *profile; const char *file; const char *sha256; const char *companion; const char *companionSha256; };',
            'inline constexpr Tool tools[] = {']
    for profile,facts in tools['profiles'].items():
        companions=facts.get('companions',[])
        if len(companions)>1:raise ValueError('Only one archive tool companion is supported')
        companion=companions[0] if companions else {}
        lines.append('{'+','.join(json.dumps(value) for value in (profile,Path(facts['file']).name,facts['sha256'],
            Path(companion['file']).name if companion else '',companion.get('sha256','')))+'},')
    return '\n'.join(lines+['};','}',''])


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--empty-secret',type=Path)
    args=parser.parse_args();content=generate()
    if not args.output.exists() or args.output.read_text(encoding='utf-8')!=content:
        args.output.parent.mkdir(parents=True,exist_ok=True)
        args.output.write_text(content,encoding='utf-8',newline='\n')
    if args.empty_secret:write_header(args.empty_secret)


if __name__=='__main__':main()
