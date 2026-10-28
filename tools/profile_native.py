# SPDX-License-Identifier: MIT
"""Sample our Windows x64 process; always resume the briefly paused thread.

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
from common import digest


def linker_map(path, image, functions_only=True):
    """Resolve executable symbols (or requested data) from this PE's local map.

    Addresses are RVAs, so ASLR is handled by the loaded module base. This is
    nearest-symbol attribution, not a source line or an instruction profile.
    Timestamp, image base and section-relative addresses must agree with PE.
    """
    with image.open('rb') as stream:
        stream.seek(0x3c); pe = struct.unpack('<I', stream.read(4))[0]
        stream.seek(pe + 4)
        machine, count, stamp, _, _, optional, _ = struct.unpack('<HHIIIHH', stream.read(20))
        if machine != 0x8664:
            raise ValueError('Native map requires an AMD64 PE')
        stream.seek(pe + 48); preferred = struct.unpack('<Q', stream.read(8))[0]
        stream.seek(pe + 24 + optional)
        sections = []
        for _ in range(count):
            row = stream.read(40)
            size, rva = struct.unpack_from('<II', row, 8)
            flags = struct.unpack_from('<I', row, 36)[0]
            sections.append((rva, size, bool(flags & 0x20000000)))
    text = path.read_text(encoding='utf-8', errors='strict')
    map_stamp = re.search(r'Timestamp is ([0-9a-fA-F]+)\b', text)
    map_base = re.search(r'Preferred load address is ([0-9a-fA-F]+)\b', text)
    if not map_stamp or not map_base or int(map_stamp[1], 16) != stamp or int(map_base[1], 16) != preferred:
        raise ValueError('Native map timestamp or image base differs from the PE')
    result = []
    for match in re.finditer(r'^\s*([0-9a-fA-F]{4}):([0-9a-fA-F]{8})\s+(\S+)\s+([0-9a-fA-F]{16})\s+(.+)$', text, re.M):
        section, offset, name, absolute, owner = match.groups()
        section, offset, absolute = int(section, 16), int(offset, 16), int(absolute, 16)
        if section == 0:  # Linker absolute constants, never code addresses.
            continue
        if section > len(sections):
            raise ValueError('Native map section is outside the PE')
        rva, size, executable = sections[section - 1]
        if offset >= size or absolute != preferred + rva + offset:
            raise ValueError('Native map symbol differs from its PE section')
        if executable or not functions_only:
            result.append((rva + offset, name))
    if not result:
        raise ValueError('Native map has no executable symbols')
    return sorted(set(result))


def verified_receipt(path, field):
    record = json.loads(path.read_text(encoding='utf-8'))
    image = Path(record[field]).resolve()
    if digest(image) != record['sha256']:
        raise ValueError('Profile image differs from its built receipt')
    if field == 'executable':
        for name, expected in record['runtime_libraries'].items():
            if Path(name).name != name or digest(image.parent / name) != expected:
                raise ValueError('Profile runtime closure differs: ' + name)
    return image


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


def pdb_names(modules,ips,symbol_dir=None):
    """Resolve our local host/GPU PDBs; DbgHelp checks the PE debug identity.

    Search only explicit local build directories. The integrated CPU DLL uses
    its separately verified linker map, rather than a guessed PDB or CPU ABI.
    """
    owned=[m for m in modules if Path(m['path']).name.startswith('gcnllr-')]
    if not owned:return {}
    dbg=c.WinDLL('dbghelp',use_last_error=True)
    dbg.SymInitializeW.argtypes=[w.HANDLE,w.LPCWSTR,w.BOOL];dbg.SymInitializeW.restype=w.BOOL
    dbg.SymCleanup.argtypes=[w.HANDLE]
    dbg.SymLoadModuleExW.argtypes=[w.HANDLE,w.HANDLE,w.LPCWSTR,w.LPCWSTR,c.c_uint64,w.DWORD,c.c_void_p,w.DWORD]
    dbg.SymLoadModuleExW.restype=c.c_uint64
    dbg.SymFromAddrW.argtypes=[w.HANDLE,c.c_uint64,c.POINTER(c.c_uint64),c.c_void_p];dbg.SymFromAddrW.restype=w.BOOL
    # IMAGEHLP_MODULE64 from the Windows SDK (ANSI variant, 1680 bytes).
    # Do not label an entire DLL using its nearest exported entry when no
    # matching PDB was loaded. SymPdb=3; SymExport=4 is not function evidence.
    class ModuleSymbols(c.Structure):
        _fields_=[('size',w.DWORD),('base',c.c_uint64),
                  *[(n,w.DWORD) for n in ('image_size','stamp','checksum','symbols','kind')],
                  ('module',c.c_char*32),('image',c.c_char*256),('loaded_image',c.c_char*256),
                  ('pdb',c.c_char*256),('cv_signature',w.DWORD),('cv_data',c.c_char*780),
                  ('pdb_signature',w.DWORD),('guid',c.c_ubyte*16),('age',w.DWORD),
                  *[(n,w.BOOL) for n in ('pdb_unmatched','dbg_unmatched','lines','globals','types','indexed','publics')],
                  ('machine',w.DWORD),('reserved',w.DWORD)]
    if c.sizeof(ModuleSymbols)!=1680:raise RuntimeError('Unexpected Windows DbgHelp structure ABI')
    dbg.SymGetModuleInfo64.argtypes=[w.HANDLE,c.c_uint64,c.POINTER(ModuleSymbols)]
    dbg.SymGetModuleInfo64.restype=w.BOOL
    dbg.SymSetOptions.argtypes=[w.DWORD];dbg.SymSetOptions.restype=w.DWORD
    dbg.SymSetOptions(0x00000002|0x00000004|0x00000200|0x00080000)
    # A unique nonzero symbol-session identity, not a live process invasion.
    identity=c.create_string_buffer(1);session=c.c_void_p(c.addressof(identity))
    paths=([str(symbol_dir.resolve())] if symbol_dir else [])+sorted({str(Path(m['path']).parent) for m in owned})
    if not dbg.SymInitializeW(session,';'.join(paths),False):return {}
    result={}
    try:
        loaded=[m for m in owned if dbg.SymLoadModuleExW(session,None,m['path'],None,m['base'],m['size'],None,0)]
        buffer=c.create_string_buffer(88+2048);c.c_uint32.from_buffer(buffer,0).value=88
        c.c_uint32.from_buffer(buffer,80).value=1024;displacement=c.c_uint64()
        for ip in set(ips):
            module=next((m for m in loaded if m['base']<=ip<m['base']+m['size']),None)
            if module and dbg.SymFromAddrW(session,ip,c.byref(displacement),buffer):
                info=ModuleSymbols();info.size=c.sizeof(info)
                if not dbg.SymGetModuleInfo64(session,ip,c.byref(info)) or info.kind!=3 or info.pdb_unmatched or info.dbg_unmatched:
                    continue
                if 'symbols' not in module:
                    path=Path(info.pdb.decode('mbcs')).resolve(strict=True)
                    module['symbols']={'path':str(path),'sha256':digest(path),
                                       'age':info.age,'guid':bytes(info.guid).hex(),
                                       'kind':'matching PDB; exports alone rejected'}
                length=c.c_uint32.from_buffer(buffer,76).value
                result[ip]=Path(module['path']).name+'!'+c.wstring_at(c.addressof(buffer)+84,min(length,1023))
    finally:dbg.SymCleanup(session)
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    parser.add_argument('--seconds',type=float,default=20)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--host-receipt',type=Path,
                        help='Required for the integrated native-reset host; verifies its runtime closure')
    parser.add_argument('--module-receipt',type=Path,help='Built native CPU module receipt')
    parser.add_argument('--native-map',type=Path,help='Local linker map for that exact CPU module')
    parser.add_argument('--native-cpu',action='store_true',
                        help='Sample the verified ABI-6 module bw_guest_cpu PC/LR alongside host RIP')
    parser.add_argument('--thread-id',type=int,help='Owned thread ID; defaults to the oldest process thread')
    parser.add_argument('--symbol-dir',type=Path,help='Explicit local directory containing matching host/GPU PDBs')
    args=parser.parse_args()
    if os.name!='nt' or c.sizeof(c.c_void_p)!=8 or platform.machine().lower() not in ('amd64','x86_64'):
        raise SystemExit('Requires Windows x64')
    if not 1<=args.seconds<=60:raise ValueError('Use a bounded 1–60 second diagnostic')
    if bool(args.native_map) != bool(args.module_receipt):
        parser.error('--native-map and --module-receipt are required together')
    if args.native_cpu and (not args.native_map or not args.host_receipt):
        parser.error('--native-cpu requires native-map, module-receipt and host-receipt')
    if args.native_cpu and json.loads(args.host_receipt.read_text())['firmware']['identity']['cpu_abi'] != 6:
        raise ValueError('Native CPU sampling requires the checked ABI-6 prefix')
    host_image = verified_receipt(args.host_receipt, 'executable') if args.host_receipt else None
    native_image = verified_receipt(args.module_receipt, 'module') if args.module_receipt else None
    native_symbols = linker_map(args.native_map, native_image) if native_image else []
    native_addresses = [a for a, _ in native_symbols]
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
        integrated = executable.stem == 'gcnllr-native-reset'
        if integrated and (host_image is None or executable.resolve() != host_image):
            raise ValueError('Integrated sampling requires its exact verified host receipt')
        if host_image and executable.resolve() != host_image:
            raise ValueError('Loaded process differs from the verified host')
        if not integrated and (not re.fullmatch(r'gcnllr-(?:native(?:-optimized(?:-lle-graphics)?(?:-lle-firmware)?(?:-lle-clock)?)?|bios-aurora|reference)(?:-dsp-aot)?(?:-strict)?',executable.stem) or executable.suffix!='.exe'):
            raise ValueError('Refusing to suspend a process outside our BIOS products')
        native_module = next((m for m in modules if Path(m['path']).resolve() == native_image), None) if native_image else None
        if native_image and native_module is None:
            raise ValueError('Verified native CPU module is not loaded in this process')
        # The registered diagnostic context points at this build's real CPU.
        # Resolve its local COFF data symbol; never guess another process's
        # address or call code in the sampled process. CPUState's checked
        # DolRecomp prefix puts PC/LR at byte640/644 on this supported ABI.
        with executable.open('rb') as stream:
            stream.seek(0x3c);pe=struct.unpack('<I',stream.read(4))[0]
            stream.seek(pe+48);preferred=struct.unpack('<Q',stream.read(8))[0]
        # The integrated host has no legacy s_ctx. Its optional ABI-6 module
        # storage is resolved independently below, from a verified local map.
        contexts=[] if integrated else [a for a,n in symbols(executable,False) if n=='s_ctx' or n.startswith('s_ctx.lto_priv.')]
        cpu_pointer=c.c_uint64();copied=c.c_size_t();cpu_address=0
        if len(contexts)==1 and kernel.ReadProcessMemory(process,modules[0]['base']+contexts[0]-preferred,
                c.byref(cpu_pointer),8,c.byref(copied)) and copied.value==8:
            cpu_address=cpu_pointer.value
        if args.native_cpu:
            states=[a for a,n in linker_map(args.native_map,native_image,False) if n=='bw_guest_cpu']
            if len(states)!=1:raise ValueError('Expected exactly one native CPU storage symbol')
            cpu_address=native_module['base']+states[0]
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
        if args.thread_id is not None and args.thread_id not in {tid for _, tid in candidates}:
            raise ValueError('Requested thread does not belong to the verified process')
        tid=args.thread_id if args.thread_id is not None else min(candidates)[1]
        thread=kernel.OpenThread(0x4A,False,tid)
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
    counts=Counter();by_module=Counter();pdb=pdb_names(modules,samples,args.symbol_dir)
    for ip in samples:
        module=next((m for m in modules if m['base']<=ip<m['base']+m['size']),None)
        if not module:counts['unmapped']+=1;continue
        label=Path(module['path']).name;by_module[label]+=1
        if ip in pdb:label=pdb[ip]
        elif module is modules[0] and syms:
            pos=bisect_right(addresses,ip-module['base']+preferred)-1
            label=syms[pos][1] if pos>=0 else label
        elif module is native_module:
            pos=bisect_right(native_addresses,ip-module['base'])-1
            if pos>=0:label='native-map:'+native_symbols[pos][1]
        counts[label]+=1
    result={'pid':args.pid,'thread':tid,'seconds':time.perf_counter()-start,'samples':len(samples),
            'qualification':'diagnostic suspension sampling; not pacing acceptance',
            'modules':modules,'module_counts':dict(by_module),
            'rip_counts':[[ip,count] for ip,count in Counter(samples).items()],
            'trace':trace,'guest_pc_available':bool(cpu_address),
            'process_threads':[{'created':created,'tid':thread_id} for created,thread_id in candidates],
            'source_evidence': {name: {'path':str(path.resolve()),'sha256':digest(path)}
                for name,path in [('tool',Path(__file__)),('host_receipt',args.host_receipt),
                                  ('module_receipt',args.module_receipt),('native_map',args.native_map)] if path},
            'native_map_attribution':'Nearest executable symbol; instruction/line attribution unavailable' if native_symbols else None,
            'symbol_directory':str(args.symbol_dir.resolve()) if args.symbol_dir else None,
            'functions':[{'name':n,'samples':v,'percent':100*v/len(samples)} for n,v in counts.most_common(40)],
            'all_functions':dict(counts)}
    args.out.parent.mkdir(parents=True,exist_ok=True)
    with args.out.open('x') as output:output.write(json.dumps(result,indent=2)+'\n')
    print(json.dumps({'samples':len(samples),'top':result['functions'][:20]}))


if __name__=='__main__':main()
