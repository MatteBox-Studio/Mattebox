"""Match local AMD64 COFF function bytes to a captured PE function (no symbols downloaded)."""
from pathlib import Path
import struct
import sys
import pefile


def functions(path):
    data=path.read_bytes()
    if len(data)<20 or struct.unpack_from('<H',data)[0]!=0x8664:
        return
    _,count,_,symbols,number,optional,_=struct.unpack_from('<HHIIIHH',data)
    strings=symbols+number*18
    if strings+4>len(data):
        return
    for index in range(number):
        offset=symbols+index*18
        if offset+18>len(data):
            break
        name,value,section,kind,storage,_=struct.unpack_from('<8sIhHBB',data,offset)
        if not 0<section<=count or not kind&0x20 or storage not in (2,3):
            continue
        if name[:4]==b'\0'*4:
            begin=strings+struct.unpack_from('<I',name,4)[0]
            name=data[begin:data.find(b'\0',begin)]
        header=20+optional+(section-1)*40
        label,_,_,size,start,relocations,_,relocation_count,_,_=struct.unpack_from('<8sIIIIIIHHI',data,header)
        if not label.startswith(b'.text') or value>=size:
            continue
        length=min(96,size-value)
        mask=bytearray(b'\xff'*length)
        for item in range(relocation_count):
            at,_,relocation=struct.unpack_from('<IIH',data,relocations+10*item)
            width=8 if relocation==1 else 4
            for byte in range(max(0,at-value),min(length,at-value+width)):
                mask[byte]=0
        yield name.decode('ascii',errors='replace'),value,data[start+value:start+value+length],mask


def main():
    image=pefile.PE(sys.argv[1]);rva=int(sys.argv[2],0);root=Path(sys.argv[3])
    entry=next(item.struct for item in image.DIRECTORY_ENTRY_EXCEPTION if item.struct.BeginAddress<=rva<item.struct.EndAddress)
    code=image.get_data(entry.BeginAddress,min(96,entry.EndAddress-entry.BeginAddress))
    print('PE function',hex(entry.BeginAddress),hex(entry.EndAddress),'return offset',hex(rva-entry.BeginAddress))
    for path in root.rglob('*.obj'):
        for name,offset,candidate,mask in functions(path):
            length=min(len(code),len(candidate))
            if length<16 or sum(bool(byte) for byte in mask[:length])<12:
                continue
            if all(not mask[i] or code[i]==candidate[i] for i in range(length)):
                print(path,name,'section offset',hex(offset),'matched bytes',length)


if __name__=='__main__':
    main()
