# SPDX-License-Identifier: MIT
"""Keep native observation prefixes independent of title-owned source hooks."""
from contextlib import contextmanager
from difflib import SequenceMatcher
import re

PREFIX=re.compile(r'^    (?:/\* native-fpu \*/.*|cpu->instruction_pc=DR_NATIVE_GUEST_PC\(0x[0-9A-F]+u\);.*|active\.remaining_cycles=[0-9]+u;|\+\+cpu->instructions;)\n$')

LIVE='dr_hook_live'

def hook_body(entry,leave,body):
    """Return a body whose title hooks run only for a true call.

    A body entered at a call-return point (cpu->continue_pc set after a miss,
    restart or interpreted stretch) continues a call whose entry hook ran, if
    at all, in a native frame that no longer exists: its registers are not the
    call's arguments and the entry's locals are gone. Such an entry skips the
    entry statements (C permits jumping past non-VLA declarations) and every
    exit statement, so hook state is never read uninitialized and nothing is
    closed that this frame did not open.
    """
    if leave:
        exits=len(re.findall(r'\breturn;',body))
        if not exits:raise ValueError('Native hook has no exit')
        guarded='if('+LIVE+'){ '+leave+' }'
        # Keep standalone return lines intact so observation restoration
        # can still identify a guest blr containing no other operation.
        body,count=re.subn(r'(?m)^([ \t]*)return;',lambda m:
            m[1]+'{ '+guarded+'\n'+m[0]+'\n'+m[1]+'}',body)
        body,conditional=re.subn(r'(?m)^([ \t]*)(if\s*\([^\n]+\)) return;',lambda m:
            m[1]+m[2]+' { '+guarded+' return; }',body)
        if count+conditional!=exits:raise ValueError('Unrecognized native return')
    prologue=('    const bool '+LIVE+'=!cpu->continue_pc;\n'
              '    if(!'+LIVE+')goto dr_hook_continue;\n')
    return prologue+entry+'\n    dr_hook_continue:;\n    (void)'+LIVE+';\n'+body

def wrap_bodies(directory, hooks, *, rel=False, preamble=''):
    """Add title-owned entry/exit bodies without bypassing a generated return.

    Hooks map original addresses to (entry, exit) C statements. Validate the
    complete set before writing. Compound return statements preserve one-line
    conditionals and tail exits as well as ordinary returns. Hooks run only
    for true calls; see hook_body.
    """
    pending=[];remaining={f'{int(address,0):08X}':value for address,value in hooks.items()}
    pattern=re.compile(r'(static void dr_native_body_([0-9A-F]{8})\(DrNativeCpu\* cpu, u8\* mem\) \{\n)(.*?)(\n\}\n)',re.S)
    seen=set()
    for path in directory.glob('native_rel_[0-9]*.c' if rel else 'native_[0-9]*.c'):
        source=path.read_text(encoding='utf-8')
        def decorate(match):
            address=match[2]
            if address not in remaining:return match[0]
            if address in seen:raise ValueError('Duplicate native hook body: '+address)
            seen.add(address)
            binding=remaining[address]
            try:
                original=match[3]
                if callable(binding):
                    entry,leave,original=binding(original)
                else:
                    entry,leave=binding
                body=hook_body(entry,leave,original)
            except ValueError as error:raise ValueError(str(error)+': '+address) from None
            return match[1]+body+match[4]
        result=pattern.sub(decorate,source)
        if result!=source:pending.append((path,preamble+result))
    missing=remaining.keys()-seen
    if missing:raise ValueError('Missing native hook bodies: '+', '.join(sorted(missing)))
    for path,result in pending:path.write_text(result,encoding='utf-8',newline='\n')

def wrap_rel_symbols(directory, module, canonical, hooks, preamble=''):
    """Bind named functions in this verified REL, before runtime relocation."""
    addresses={}
    for symbol in module['symbols']:
        name=symbol['name']
        if name not in hooks:continue
        section=module['binary_sections'][symbol['section']]
        if symbol['type']!='function' or section['kind']!='code' or name in addresses:
            raise ValueError('Invalid or ambiguous REL hook: '+name)
        addresses[name]=hex(canonical+section['file_offset']+symbol['start'])
    missing=hooks.keys()-addresses.keys()
    if missing or len(set(addresses.values()))!=len(hooks):
        raise ValueError('Missing or aliased REL hook: '+str(sorted(missing)))
    wrap_bodies(directory,{addresses[k]:v for k,v in hooks.items()},rel=True,preamble=preamble)

@contextmanager
def source_hooks(directory):
    """Hooks see instruction bodies; restore each observation at the first
    surviving line of that original instruction, after any inserted host glue.
    A hook that removes an entire instruction boundary fails visibly. The
    native entry guard and complete locals frame remain outside this view.
    """
    records=[]
    for path in directory.glob('native_*.c'):
        text=path.read_text(encoding='utf-8');lines=text.splitlines(keepends=True)
        plain=[];prefixes=[]
        for line in lines:
            if PREFIX.fullmatch(line):
                if prefixes and prefixes[-1][0]==len(plain):prefixes[-1][1].append(line)
                else:prefixes.append((len(plain),[line]))
            else:plain.append(line)
        if prefixes:
            path.write_text(''.join(plain),encoding='utf-8',newline='\n')
            records.append((path,text,plain,prefixes))
    try:yield
    finally:
        for path,original,before,prefixes in records:
            after=path.read_text(encoding='utf-8').splitlines(keepends=True)
            if after==before:
                path.write_text(original,encoding='utf-8',newline='\n');continue
            matching=SequenceMatcher(None,before,after,autojunk=False).get_matching_blocks()
            inserts={}
            block=0
            for index,(position,prefix) in enumerate(prefixes):
                stop=prefixes[index+1][0] if index+1<len(prefixes) else len(before)
                while block<len(matching) and matching[block].a+matching[block].size<=position:block+=1
                candidate=block
                mapped=False
                while candidate<len(matching) and matching[candidate].a<stop:
                    span=matching[candidate];anchor=max(position,span.a)
                    if anchor<min(stop,span.a+span.size):
                        target=span.b+anchor-span.a
                        inserts.setdefault(target,[]).extend(prefix);mapped=True;break
                    candidate+=1
                if not mapped:
                    raise ValueError('Title hook removed a native observation boundary in '+path.name+': '+''.join(prefix).strip())
            result=[]
            for index,line in enumerate(after):
                result.extend(inserts.get(index,[]));result.append(line)
            path.write_text(''.join(result),encoding='utf-8',newline='\n')
