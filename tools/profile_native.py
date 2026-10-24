# SPDX-License-Identifier: MIT
"""Sample our Windows x64 BIOS process; always resume the briefly paused thread.

Diagnostic only: suspension perturbs timing, so this cannot qualify pacing.
Uses Microsoft CONTEXT_AMD64 control fields (ContextFlags=48, Rip=248).
https://learn.microsoft.com/windows/win32/api/winnt/ns-winnt-context
"""
import argparse
from bisect import bisect_right
from collections import Counter
import ctypes as c
from ctypes import wintypes as w
import json
import mmap
import os
import re
import platform
from pathlib import Path
import struct
import time


def symbols(path, functions_only=True):
    with path.open('rb') as stream, mmap.mmap(stream.fileno(),0,access=mmap.ACCESS_READ) as data:
        pe=struct.unpack_from('<I',data,0x3c)[0]
        machine,sections,stamp,table,count,opt_size,flags=struct.unpack_from('<HHIIIHH',data,pe+4)
        if machine!=0x8664:raise ValueError('Only AMD64 diagnostic sampling is supported')
        image_base=struct.unpack_from('<Q',data,pe+24+24)[0]
        section_table=pe+24+opt_size
        virtual=[struct.unpack_from('<I',data,section_table+i*40+12)[0] for i in range(sections)]
        strings=table+count*18
        result=[];i=0
        while i<count:
            name,value,section,kind,storage,aux=struct.unpack_from('<8sIhHBB',data,table+i*18)
            if section>0 and (not functions_only or kind&0x20) and storage in (2,3):
                if name[:4]==bytes(4):
                    start=strings+struct.unpack_from('<I',name,4)[0]
                    name=data[start:data.find(b'\0',start)]
                else:name=name.rstrip(b'\0')
                result.append((image_base+virtual[section-1]+value,name.decode('utf-8','replace')))
            i+=1+aux
        return sorted(result)


def pdb_names(modules,ips):
    """Read only our adjacent PDB; no symbol server or broad search path."""
    gpu=next((m for m in modules if Path(m['path']).name=='gcnllr-native-gx.dll'),None)
    if not gpu or not Path(gpu['path']).with_suffix('.pdb').is_file():return {}
    dbg=c.WinDLL('dbghelp',use_last_error=True)
    dbg.SymInitializeW.argtypes=[w.HANDLE,w.LPCWSTR,w.BOOL];dbg.SymInitializeW.restype=w.BOOL
    dbg.SymCleanup.argtypes=[w.HANDLE]
    dbg.SymLoadModuleExW.argtypes=[w.HANDLE,w.HANDLE,w.LPCWSTR,w.LPCWSTR,c.c_uint64,w.DWORD,c.c_void_p,w.DWORD]
    dbg.SymLoadModuleExW.restype=c.c_uint64
    dbg.SymFromAddrW.argtypes=[w.HANDLE,c.c_uint64,c.POINTER(c.c_uint64),c.c_void_p];dbg.SymFromAddrW.restype=w.BOOL
    dbg.SymSetOptions(0x00000002|0x00000004|0x00000200|0x00080000)
    # A unique nonzero symbol-session identity, not a live process invasion.
    identity=c.create_string_buffer(1);session=c.c_void_p(c.addressof(identity))
    if not dbg.SymInitializeW(session,str(Path(gpu['path']).parent),False):return {}
    result={}
    try:
        if not dbg.SymLoadModuleExW(session,None,gpu['path'],None,gpu['base'],gpu['size'],None,0):return {}
        buffer=c.create_string_buffer(88+2048);c.c_uint32.from_buffer(buffer,0).value=88
        c.c_uint32.from_buffer(buffer,80).value=1024;displacement=c.c_uint64()
        for ip in set(ips):
            if gpu['base']<=ip<gpu['base']+gpu['size'] and dbg.SymFromAddrW(session,ip,c.byref(displacement),buffer):
                length=c.c_uint32.from_buffer(buffer,76).value
                result[ip]=c.wstring_at(c.addressof(buffer)+84,min(length,1023))
    finally:dbg.SymCleanup(session)
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    parser.add_argument('--seconds',type=float,default=20)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    if os.name!='nt' or c.sizeof(c.c_void_p)!=8 or platform.machine().lower() not in ('amd64','x86_64'):
        raise SystemExit('Requires Windows x64')
    if not 1<=args.seconds<=60:raise ValueError('Use a bounded 1–60 second diagnostic')
    kernel=c.WinDLL('kernel32',use_last_error=True);psapi=c.WinDLL('psapi',use_last_error=True)
    kernel.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];kernel.OpenProcess.restype=w.HANDLE
    kernel.CloseHandle.argtypes=[w.HANDLE]
    kernel.OpenThread.argtypes=[w.DWORD,w.BOOL,w.DWORD];kernel.OpenThread.restype=w.HANDLE
    kernel.CreateToolhelp32Snapshot.argtypes=[w.DWORD,w.DWORD];kernel.CreateToolhelp32Snapshot.restype=w.HANDLE
    kernel.SuspendThread.argtypes=[w.HANDLE];kernel.SuspendThread.restype=w.DWORD
    kernel.ResumeThread.argtypes=[w.HANDLE];kernel.ResumeThread.restype=w.DWORD
    kernel.GetThreadContext.argtypes=[w.HANDLE,c.c_void_p];kernel.GetThreadContext.restype=w.BOOL
    kernel.GetThreadTimes.argtypes=[w.HANDLE,*([c.POINTER(w.FILETIME)]*4)];kernel.GetThreadTimes.restype=w.BOOL
    kernel.ReadProcessMemory.argtypes=[w.HANDLE,c.c_void_p,c.c_void_p,c.c_size_t,c.POINTER(c.c_size_t)]
    kernel.ReadProcessMemory.restype=w.BOOL
    psapi.EnumProcessModules.argtypes=[w.HANDLE,c.POINTER(w.HMODULE),w.DWORD,c.POINTER(w.DWORD)]
    psapi.GetModuleFileNameExW.argtypes=[w.HANDLE,w.HMODULE,w.LPWSTR,w.DWORD]
    class ModuleInfo(c.Structure):_fields_=[('base',c.c_void_p),('size',w.DWORD),('entry',c.c_void_p)]
    psapi.GetModuleInformation.argtypes=[w.HANDLE,w.HMODULE,c.POINTER(ModuleInfo),w.DWORD]
    class ThreadEntry(c.Structure):
        _fields_=[('size',w.DWORD),('usage',w.DWORD),('tid',w.DWORD),('pid',w.DWORD),
                  ('base',w.LONG),('delta',w.LONG),('flags',w.DWORD)]
    kernel.Thread32First.argtypes=[w.HANDLE,c.POINTER(ThreadEntry)];kernel.Thread32First.restype=w.BOOL
    kernel.Thread32Next.argtypes=[w.HANDLE,c.POINTER(ThreadEntry)];kernel.Thread32Next.restype=w.BOOL
    process=kernel.OpenProcess(0x410,False,args.pid)
    if not process:raise c.WinError(c.get_last_error())
    modules=[];thread=None
    try:
        handles=(w.HMODULE*1024)();needed=w.DWORD()
        if not psapi.EnumProcessModules(process,handles,c.sizeof(handles),c.byref(needed)):raise c.WinError(c.get_last_error())
        for handle in handles[:needed.value//c.sizeof(w.HMODULE)]:
            name=c.create_unicode_buffer(32768);info=ModuleInfo()
            if not psapi.GetModuleFileNameExW(process,handle,name,len(name)) or not psapi.GetModuleInformation(process,handle,c.byref(info),c.sizeof(info)):continue
            modules.append({'base':info.base,'size':info.size,'path':name.value})
        executable=Path(modules[0]['path'])
        if not re.fullmatch(r'gcnllr-(?:native(?:-optimized(?:-lle-graphics)?(?:-lle-firmware)?(?:-lle-clock)?)?|bios-aurora|reference)(?:-dsp-aot)?(?:-strict)?',executable.stem) or executable.suffix!='.exe':
            raise ValueError('Refusing to suspend a process outside our BIOS products')
        # The registered diagnostic context points at this build's real CPU.
        # Resolve its local COFF data symbol; never guess another process's
        # address or call code in the sampled process. CPUState's checked
        # DolRecomp prefix puts PC/LR at byte640/644 on this supported ABI.
        with executable.open('rb') as stream:
            stream.seek(0x3c);pe=struct.unpack('<I',stream.read(4))[0]
            stream.seek(pe+48);preferred=struct.unpack('<Q',stream.read(8))[0]
        contexts=[a for a,n in symbols(executable,False) if n=='s_ctx' or n.startswith('s_ctx.lto_priv.')]
        cpu_pointer=c.c_uint64();copied=c.c_size_t();cpu_address=0
        if len(contexts)==1 and kernel.ReadProcessMemory(process,modules[0]['base']+contexts[0]-preferred,
                c.byref(cpu_pointer),8,c.byref(copied)) and copied.value==8:
            cpu_address=cpu_pointer.value
        snap=kernel.CreateToolhelp32Snapshot(4,0);candidates=[]
        if snap==c.c_void_p(-1).value:raise c.WinError(c.get_last_error())
        try:
            entry=ThreadEntry();entry.size=c.sizeof(entry);valid=kernel.Thread32First(snap,c.byref(entry))
            while valid:
                if entry.pid==args.pid:
                    h=kernel.OpenThread(0x4A,False,entry.tid)
                    if h:
                        created,exited,kt,ut=w.FILETIME(),w.FILETIME(),w.FILETIME(),w.FILETIME()
                        if kernel.GetThreadTimes(h,c.byref(created),c.byref(exited),c.byref(kt),c.byref(ut)):
                            candidates.append(((created.dwHighDateTime<<32)|created.dwLowDateTime,entry.tid))
                        kernel.CloseHandle(h)
                valid=kernel.Thread32Next(snap,c.byref(entry))
        finally:kernel.CloseHandle(snap)
        if not candidates:raise RuntimeError('No owned thread found')
        tid=min(candidates)[1];thread=kernel.OpenThread(0x4A,False,tid)
        if not thread:raise c.WinError(c.get_last_error())
        storage=c.create_string_buffer(1248);context=(c.addressof(storage)+15)&~15
        c.c_uint32.from_address(context+48).value=0x100001
        samples=[];trace=[];guest=(c.c_uint32*6)();start=time.perf_counter()
        while time.perf_counter()-start<args.seconds:
            if kernel.SuspendThread(thread)==0xFFFFFFFF:break
            try:
                if not kernel.GetThreadContext(thread,context):raise c.WinError(c.get_last_error())
                ip=c.c_uint64.from_address(context+248).value;samples.append(ip)
                item={'time_ns':time.perf_counter_ns(),'rip':ip}
                if cpu_address and kernel.ReadProcessMemory(process,cpu_address+640,guest,c.sizeof(guest),c.byref(copied)) and copied.value==c.sizeof(guest):
                    item.update(guest_pc=guest[0],guest_lr=guest[1],fpscr=guest[5])
                if kernel.GetThreadTimes(thread,c.byref(created),c.byref(exited),c.byref(kt),c.byref(ut)):
                    item.update(kernel_ns=100*((kt.dwHighDateTime<<32)|kt.dwLowDateTime),
                                user_ns=100*((ut.dwHighDateTime<<32)|ut.dwLowDateTime))
                trace.append(item)
            finally:
                if kernel.ResumeThread(thread)==0xFFFFFFFF:raise c.WinError(c.get_last_error())
            time.sleep(.0047)
    finally:
        if thread:kernel.CloseHandle(thread)
        kernel.CloseHandle(process)
    syms=symbols(executable);addresses=[a for a,n in syms]
    # Read the preferred image base directly; its alignment is not assumed.
    with executable.open('rb') as stream:
        stream.seek(0x3c);pe=struct.unpack('<I',stream.read(4))[0]
        stream.seek(pe+48);preferred=struct.unpack('<Q',stream.read(8))[0]
    counts=Counter();by_module=Counter();pdb=pdb_names(modules,samples)
    for ip in samples:
        module=next((m for m in modules if m['base']<=ip<m['base']+m['size']),None)
        if not module:counts['unmapped']+=1;continue
        label=Path(module['path']).name;by_module[label]+=1
        if module is modules[0] and syms:
            pos=bisect_right(addresses,ip-module['base']+preferred)-1
            label=syms[pos][1] if pos>=0 else label
        elif ip in pdb:label=pdb[ip]
        counts[label]+=1
    result={'pid':args.pid,'thread':tid,'seconds':time.perf_counter()-start,'samples':len(samples),
            'qualification':'diagnostic suspension sampling; not pacing acceptance',
            'modules':modules,'module_counts':dict(by_module),
            'rip_counts':[[ip,count] for ip,count in Counter(samples).items()],
            'trace':trace,'guest_pc_available':bool(cpu_address),
            'functions':[{'name':n,'samples':v,'percent':100*v/len(samples)} for n,v in counts.most_common(40)]}
    args.out.parent.mkdir(parents=True,exist_ok=True)
    with args.out.open('x') as output:output.write(json.dumps(result,indent=2)+'\n')
    print(json.dumps({'samples':len(samples),'top':result['functions'][:20]}))


if __name__=='__main__':main()
