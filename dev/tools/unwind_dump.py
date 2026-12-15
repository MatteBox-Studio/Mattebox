"""Offline AMD64 PE unwind metadata reader for locally captured minidumps."""
import bisect
from pathlib import Path
import struct
import sys
import pefile
import ctypes


def inspect(path, image_root=None):
    data=path.read_bytes()
    def unpack(fmt,offset):return struct.unpack_from('<'+fmt,data,offset)
    streams={}
    count,rva=unpack('II',8)
    for i in range(min(count,1024)):
        kind,size,where=unpack('III',rva+12*i);streams[kind]=(where,size)
    modules=[];where,_=streams[4]
    for i in range(unpack('I',where)[0]):
        offset=where+4+i*108;base,size=unpack('QI',offset);name_rva=unpack('I',offset+20)[0]
        length=unpack('I',name_rva)[0];name=data[name_rva+4:name_rva+4+length].decode('utf-16le')
        module_path=Path(name.removeprefix('\\\\?\\'))
        if image_root and 'runtime' in module_path.parts:
            relative=Path(*module_path.parts[module_path.parts.index('runtime'):])
            candidate=image_root/relative
            if candidate.is_file():module_path=candidate
        modules.append(dict(base=base,size=size,timestamp=unpack('I',offset+16)[0],path=module_path,pe=None))
    memory=[];threads=[];where,_=streams[3]
    for i in range(unpack('I',where)[0]):
        offset=where+4+i*48;tid=unpack('I',offset)[0];address,size,rva=unpack('QII',offset+24)
        if rva:memory.append((address,size,rva))
        ctx_size,ctx_rva=unpack('II',offset+40);threads.append((tid,ctx_rva,ctx_size))
    if 5 in streams:
        where,_=streams[5]
        for i in range(unpack('I',where)[0]):memory.append(unpack('QII',where+4+i*16))
    if 9 in streams:
        where,_=streams[9];count,position=unpack('QQ',where)
        for i in range(count):
            base,length=unpack('QQ',where+16+i*16)
            memory.append((base,length,position));position+=length
    def read(address,size=8):
        for base,length,rva in memory:
            if base<=address and address+size<=base+length:return data[rva+address-base:rva+address-base+size]
        raise ValueError('Memory absent at 0x%x'%address)
    def pointer(address):return int.from_bytes(read(address),'little')
    def module(pc):return next((m for m in modules if m['base']<=pc<m['base']+m['size']),None)
    def image(m):
        if m['pe'] is None:
            redirected=False;previous=ctypes.c_void_p()
            if sys.platform=='win32' and ctypes.sizeof(ctypes.c_void_p)==4:
                redirected=bool(ctypes.windll.kernel32.Wow64DisableWow64FsRedirection(ctypes.byref(previous)))
            try:pe=pefile.PE(str(m['path']),fast_load=True);pe.parse_data_directories(directories=[0,3])
            finally:
                if redirected:ctypes.windll.kernel32.Wow64RevertWow64FsRedirection(previous)
            if pe.FILE_HEADER.Machine!=0x8664 or pe.FILE_HEADER.TimeDateStamp!=m['timestamp']:
                raise ValueError('Image architecture/timestamp differs from the captured module: '+str(m['path']))
            m['pe']=pe
            m['functions']=getattr(pe,'DIRECTORY_ENTRY_EXCEPTION',[]);m['starts']=[f.struct.BeginAddress for f in m['functions']]
        return m['pe']
    for tid,ctx,ctx_size in threads:
        print('THREAD',tid)
        if ctx_size<256:continue
        regs=list(unpack('16Q',ctx+120));pc=unpack('Q',ctx+248)[0]
        for level in range(64):
            m=module(pc)
            if not m:break
            pe=image(m);rva=pc-m['base'];symbol=''
            exports=getattr(getattr(pe,'DIRECTORY_ENTRY_EXPORT',None),'symbols',[])
            candidates=[e for e in exports if e.address<=rva and e.name]
            if candidates:
                e=max(candidates,key=lambda e:e.address);symbol=e.name.decode('ascii',errors='replace')+'+0x%x'%(rva-e.address)
            print('  %02d %016x %s+0x%x %s'%(level,pc,m['path'].name,rva,symbol))
            if m['path'].name.lower()=='qwindows.dll':print('    registers:',','.join('%s=%x'%(name,value) for name,value in zip(['rax','rcx','rdx','rbx','rsp','rbp','rsi','rdi','r8','r9','r10','r11','r12','r13','r14','r15'],regs)))
            index=bisect.bisect_right(m['starts'],rva)-1
            try:
                if index>=0 and rva<m['functions'][index].struct.EndAddress:
                    f=m['functions'][index].struct;unwind=f.UnwindData;depth=0
                    while unwind and depth<8:
                        depth+=1;header=pe.get_data(unwind,4);flags=header[0]>>3;prolog,count,frame=header[1:]
                        codes=pe.get_data(unwind+4,2*count);slot=0
                        while slot<count:
                            pos=codes[2*slot];opcode=codes[2*slot+1]&15;info=codes[2*slot+1]>>4;slot+=1
                            extra={1:1 if info==0 else 2,4:1,5:2,8:1,9:2}.get(opcode,0)
                            operand=int.from_bytes(codes[2*slot:2*(slot+extra)],'little');slot+=extra
                            if rva-f.BeginAddress<prolog and pos>rva-f.BeginAddress:continue
                            if opcode==0:regs[info]=pointer(regs[4]);regs[4]+=8
                            elif opcode==1:regs[4]+=operand*(8 if info==0 else 1)
                            elif opcode==2:regs[4]+=8*info+8
                            elif opcode==3:regs[4]=regs[frame&15]-16*(frame>>4)
                            elif opcode in (4,5):regs[info]=pointer(regs[4]+operand*(8 if opcode==4 else 1))
                            elif opcode in (8,9):pass
                            elif opcode==10:raise ValueError('Machine frame requires a specialized unwind')
                            else:raise ValueError('Unsupported unwind opcode %d'%opcode)
                        if flags&4:
                            chained=pe.get_data(unwind+4+((count+1)&~1)*2,12);_,_,unwind=struct.unpack('<III',chained)
                        else:break
                pc=pointer(regs[4]);regs[4]+=8
            except (ValueError,IndexError,struct.error) as error:
                print('  unwind stopped:',error);break


if __name__=='__main__':
    print('Nearest export names are hints; module offsets and PE unwind metadata drive the walk.')
    inspect(Path(sys.argv[1]),Path(sys.argv[2]) if len(sys.argv)>2 else None)
