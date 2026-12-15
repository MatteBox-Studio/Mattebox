"""One authored ChangeLog for packaging, signed notes and publication dates."""
from datetime import datetime, timedelta, timezone
import os
from pathlib import Path
import re
import tempfile
import zipfile

MAX_NOTES_BYTES=64*1024
MEMBER='runtime/ui_runtime/config/ChangeLog.md'


def publication_day():
    return datetime.now(timezone(timedelta(hours=8),'Asia/Shanghai')).date()


def normalized_release_version(value):
    return re.sub(r'(?<=\d)-release$','',value.strip().lower().removeprefix('v'))


def _section(text):
    headings=[];offset=0;fence=None
    for line in text.splitlines(keepends=True):
        marker=re.match(r'^ {0,3}(`{3,}|~{3,})',line)
        if marker:
            value=marker.group(1)
            if fence is None:fence=value
            elif value[0]==fence[0] and len(value)>=len(fence):fence=None
        elif fence is None and re.match(r'^##[ \t]+\S',line):headings.append((offset,line.rstrip('\r\n')))
        offset+=len(line)
    if not headings:raise ValueError('ChangeLog.md has no release heading')
    start,heading=headings[0];end=headings[1][0] if len(headings)>1 else len(text)
    return start,end,heading


def first_changelog_release_notes(text,expected_version):
    start,end,heading=_section(text.lstrip('\ufeff'))
    text=text.lstrip('\ufeff')
    match=re.fullmatch(r'##[ \t]+(v?[0-9][0-9A-Za-z.+_-]*)(?:[ \t]+\([^\r\n)]*\))?[ \t]*',heading)
    if not match:raise ValueError('Invalid first ChangeLog release heading')
    if normalized_release_version(match.group(1))!=normalized_release_version(expected_version):
        raise ValueError('First ChangeLog release does not match target version: '+match.group(1)+' != '+expected_version)
    body=text[start+len(heading):end].strip()
    if not body:raise ValueError('Release notes are empty')
    value='\n'.join(text[start:end].splitlines()).strip()+'\n'
    if len(value.encode('utf-8'))>MAX_NOTES_BYTES:raise ValueError('Release notes exceed 64 KiB')
    return value


def changelog_path(root):return Path(root)/'ui_runtime/config/ChangeLog.md'


def release_notes_for_publish(root,expected_version,notes_file=None,*,publication_date=None):
    path=changelog_path(root)
    if path.is_symlink():raise ValueError('ChangeLog cannot be a symbolic link')
    original=path.read_bytes();text=original.decode('utf-8-sig')
    notes=first_changelog_release_notes(text,expected_version)
    if notes_file is not None:
        alternate=Path(notes_file).read_text(encoding='utf-8-sig')
        if first_changelog_release_notes(alternate,expected_version)!=notes:
            raise ValueError('Independent notes cannot override the canonical ChangeLog section')
    if publication_date is None:return notes
    start,_,heading=_section(text)
    title=re.sub(r'[ \t]+\([^)]*\)[ \t]*$','',heading).rstrip()
    updated=text[:start]+title+' ('+publication_date.isoformat()+')'+text[start+len(heading):]
    notes=first_changelog_release_notes(updated,expected_version)
    raw=(b'\xef\xbb\xbf' if original.startswith(b'\xef\xbb\xbf') else b'')+updated.encode('utf-8')
    if raw!=original:
        descriptor,temporary=tempfile.mkstemp(prefix='.changelog-date-',dir=path.parent)
        try:
            with os.fdopen(descriptor,'wb') as stream:stream.write(raw);stream.flush();os.fsync(stream.fileno())
            if path.read_bytes()!=original:raise RuntimeError('ChangeLog changed during publication; refusing to overwrite author edits')
            os.replace(temporary,path)
        finally:Path(temporary).unlink(missing_ok=True)
    return notes


def require_bundled_changelog(archive,root,version):
    expected=changelog_path(root).read_bytes()
    first_changelog_release_notes(expected.decode('utf-8-sig'),version)
    with zipfile.ZipFile(archive) as package:
        try:entry=package.getinfo(MEMBER)
        except KeyError:raise ValueError('Signed package is missing its canonical ChangeLog') from None
        if entry.file_size!=len(expected) or package.read(entry)!=expected:
            raise ValueError('Packaged ChangeLog differs from source; rebuild and reverify after preparing the publication date')
