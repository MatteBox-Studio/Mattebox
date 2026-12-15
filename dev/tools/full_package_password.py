"""Per-product publisher password generations; never store a client-entered password."""
from dataclasses import dataclass,field
import hashlib
import json
from pathlib import Path
import re
import secrets

from publisher_secrets import PublisherSecrets


@dataclass(frozen=True)
class PasswordRecord:
    product:str
    revision:str
    fingerprint:str
    password:str=field(repr=False)


def validate_password(value):
    if not isinstance(value,str) or not value or any(ch in value for ch in '\r\n\0') or len(value.encode('utf-8'))>1024:
        raise ValueError('Full-package password must be one nonempty UTF-8 line of at most 1024 bytes')
    return value


def read_password(path):
    with Path(path).open('rb') as stream:raw=stream.read(1031)
    if len(raw)>1030:raise ValueError('Full-package password file exceeds bound')
    try:value=raw.decode('utf-8-sig')
    except UnicodeDecodeError:raise ValueError('Full-package password file is not valid UTF-8') from None
    if value.endswith('\r\n'):value=value[:-2]
    elif value.endswith('\n'):value=value[:-1]
    return validate_password(value)


def password_record(root,product,*,store=None):
    store=store or PublisherSecrets(product)
    raw=store.get('full-package-state');state=None
    if raw:
        state=json.loads(raw)
        if (not isinstance(state,dict) or state.get('schema')!=1 or state.get('product')!=product
            or type(state.get('counter')) is not int or not 1<=state['counter']<=2147483647
            or not re.fullmatch('[a-f0-9]{64}',state.get('sha256',''))):
            raise ValueError('Invalid private full-package password state; refusing silent reset')
        revision=state.get('revision')
        if revision is not None and (not isinstance(revision,str) or not re.fullmatch(str(state['counter'])+'-[a-f0-9]{32}',revision)):
            raise ValueError('Invalid private full-package password revision')
    source=Path(root)/'dev/private/full_package_password.txt'
    if source.exists():password=read_password(source)
    else:
        saved=store.get('full-package-password')
        if saved:password=validate_password(saved.decode('utf-8'))
        elif state:raise ValueError('Existing full-package password is missing; refusing silent replacement')
        else:password=secrets.token_urlsafe(24)
    fingerprint=hashlib.sha256(password.encode('utf-8')).hexdigest()
    counter=state['counter'] if state else 1
    if state and state['sha256']!=fingerprint:
        if counter==2147483647:raise ValueError('Full-package password generation exceeds bound')
        counter+=1
    # The nonce prevents two independent publisher machines' local counter 1
    # from advertising different passwords under an identical public revision.
    revision=state.get('revision') if state and state['sha256']==fingerprint else None
    revision=revision or str(counter)+'-'+secrets.token_hex(16)
    updated=dict(schema=1,product=product,counter=counter,sha256=fingerprint,revision=revision)
    # Save the password first. An interrupted state update is repaired on retry;
    # an established generation never silently creates a replacement password.
    store.put('full-package-password',password.encode('utf-8'))
    if updated!=state:store.put('full-package-state',json.dumps(updated,separators=(',',':')).encode('ascii'))
    return PasswordRecord(product,revision,fingerprint,password)


def seal_header(record=None):
    password=record.password.encode('utf-8') if record else b''
    mask=hashlib.sha256((record.product+'\n'+record.fingerprint).encode('utf-8')).digest() if record else bytes(32)
    encrypted=bytes(value^mask[index%len(mask)] for index,value in enumerate(password))
    array=lambda value:','.join(str(item) for item in value) or '0'
    return '\n'.join(['// Generated during packaging; never include a signing key.','#pragma once','#include <cstddef>',
        'namespace FullPackageSecret {','inline constexpr char revision[] = '+json.dumps(record.revision if record else '')+';',
        'inline constexpr unsigned char mask[] = {'+array(mask)+'};',
        'inline constexpr unsigned char encrypted[] = {'+array(encrypted)+'};',
        'inline constexpr std::size_t size = '+str(len(password))+';','}',''])


def write_header(path,record=None):
    path=Path(path);content=seal_header(record)
    if path.exists() and path.read_text(encoding='utf-8')==content:return
    path.parent.mkdir(parents=True,exist_ok=True)
    with path.open('w',encoding='utf-8',newline='\n') as stream:stream.write(content)
