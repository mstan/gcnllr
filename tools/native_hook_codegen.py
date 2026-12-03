# SPDX-License-Identifier: MIT
"""Keep native observation prefixes independent of title-owned source hooks."""
from contextlib import contextmanager
from difflib import SequenceMatcher
import re

PREFIX=re.compile(r'^    (?:/\* native-fpu \*/.*|cpu->instruction_pc=DR_NATIVE_GUEST_PC\(0x[0-9A-F]+u\);.*|active\.remaining_cycles=[0-9]+u;|\+\+cpu->instructions;)\n$')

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
