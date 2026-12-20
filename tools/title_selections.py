# SPDX-License-Identifier: MIT
"""Title-declared native build selections.

A title declares its host build selections in title.json `build.selections`,
using the option names of tools/recompcore_build.py with underscores. Every
declared selection is forwarded to the build, recorded in the receipt and
checked against what the build actually produced. An unknown name, an invalid
value or a selection the build did not honour fails the build. Nothing falls
back to an engine default silently.
"""
import argparse
from pathlib import Path

# Each declared selection maps onto what the host receipt records. A selection
# without a rule here cannot be verified and is therefore refused.
def _configuration(key):
    return lambda host,value:(host['configuration'].get(key),value)

def _copies(host,value):
    return (host['configuration'].get('gpu_copies'),value)

def _optional(key,auto):
    def rule(host,value):
        actual=host['configuration'].get(key)
        return (actual,actual if value==auto else value)
    return rule

RULES={
    'cycle_cap':lambda host,value:(host.get('native_cycle_cap'),value),
    'scheduler':_configuration('scheduler'),
    'xfb_memory':lambda host,value:(host['configuration'].get('protected_xfb_memory'),value=='protected'),
    'native_rel':_configuration('native_rel'),
    'sdk':_configuration('sdk'),
    'title_math':_configuration('title_math'),
    'memory_cache':_optional('memory_cache','auto'),
    'gx_worker':_configuration('gx_worker'),
    'gx_sync':_configuration('gx_sync'),
    'gx_one_copy':_configuration('gx_one_copy'),
    'gx_frame_packets':_configuration('gpu_frame_packets'),
    'gx_copies':lambda host,value:(host['configuration'].get('gpu_copies'),
        host['configuration'].get('gpu_copies') if value=='auto' else value),
    'copy_owner':_optional('copy_owner','auto'),
    'gx_submission':_configuration('gx_submission'),
    'gx_completion':_configuration('gx_completion'),
    'service_stack':_configuration('service_stack'),
    'firmware_blocks':_configuration('firmware_blocks'),
    'firmware_services':_configuration('firmware_services'),
    'firmware_gx_group':_configuration('firmware_gx_group'),
    'firmware_access':_configuration('firmware_access'),
    'firmware_sampler':_configuration('firmware_sampler'),
    'firmware_timing':_configuration('firmware_timing'),
    'persistent_geometry':_configuration('persistent_geometry'),
    'function_stack_spans':_configuration('function_stack_spans'),
    'compiled_surfaces':_configuration('compiled_surfaces'),
    'direct_display_copy':_configuration('direct_display_copy'),
    'vertex_preparation':_configuration('vertex_preparation'),
    'render_pipeline':_optional('render_pipeline','auto'),
    'firmware_cpu':_configuration('firmware_cpu'),
    'graphics':_configuration('graphics'),
    'dsp':_configuration('dsp'),
    'native_pipeline':lambda host,value:(host.get('native_pipeline'),value),
    'game_state':_configuration('game_state'),
}

# Selections that title data declares by its own binding blocks. Their
# presence is the declaration; the receipt must show the result.
GENERATION=('native_frame_wait','native_thp_video')

# Generated-code selections declared in build.selections, with their default.
# native_instruction_state keeps the per-instruction continuation state of
# the generated bodies (instruction_pc, the instruction count, unretired
# cycles of every instruction, a frame of C locals and a check at every
# call). It costs native speed, so GameCube titles generate without it unless
# a build selects it; misses still continue on the counted interpreter.
GENERATED_SELECTIONS={'native_instruction_state':False}


def declared(profile):
    build=profile.get('build',{})
    value=build.get('selections',{})
    if not isinstance(value,dict):raise ValueError('title.json build.selections must be an object')
    value=dict(value)
    # Earlier manifests declared firmware services beside the recipe.
    if 'firmware_services' in build:
        if value.setdefault('firmware_services',build['firmware_services'])!=build['firmware_services']:
            raise ValueError('title.json declares firmware_services twice with different values')
    for key,item in value.items():
        if not isinstance(key,str) or not key or key!=key.strip():
            raise ValueError('Invalid title build selection name: %r'%(key,))
        if not isinstance(item,(bool,int,str)):
            raise ValueError('Title build selection %s must be a string, integer or boolean'%key)
    return value


def boot_provider(profile):
    firmware=profile['build']['recipe']=='firmware-native'
    boot=profile['build'].get('boot','ipl' if firmware else 'hle')
    if boot not in ('hle','ipl') or (firmware and boot!='ipl'):
        raise ValueError('Invalid boot provider for this title')
    return boot


def for_boot(declaration,boot):
    # A title can specify the CPU and services for the optional original IPL.
    # Validate them even when inactive, and keep the complete declaration in
    # the receipt so editing an IPL selection still invalidates packaging.
    if boot=='ipl':return declaration
    ipl={k:v for k,v in declaration.items() if k.startswith('firmware_')}
    if ipl:host_keywords(ipl)
    return {k:v for k,v in declaration.items() if k not in ipl}


def generation(profile,selections=None):
    result={name:bool(profile.get(name)) for name in GENERATION}
    chosen=declared(profile) if selections is None else selections
    if 'idle_pollers' in profile.get('build', {}):
        # The original SDK selection leaves the guest yield body untouched.
        result['native_idle_pollers']=chosen.get('sdk','hle')=='hle'
    for name,default in GENERATED_SELECTIONS.items():
        value=chosen.get(name,default)
        if not isinstance(value,bool):raise ValueError('Title build selection %s is a boolean'%name)
        result[name]=value
    return result


def overrides(values):
    """Parse build-entry NAME=VALUE selections that replace the declaration."""
    result={}
    for item in values or ():
        name,separator,text=item.partition('=')
        if not separator or not name or name!=name.strip():raise ValueError('Write a selection as NAME=VALUE: %r'%item)
        lowered=text.lower()
        value=True if lowered=='true' else False if lowered=='false' else int(text) if text.isdigit() else text
        if name in result:raise ValueError('Selection %s is given twice'%name)
        result[name]=value
    return result


def argv(selections,vocabulary):
    """Spell declared selections as options of the receiving build entry."""
    result=[]
    for key,value in selections.items():
        if key not in vocabulary:
            raise ValueError('Unknown title build selection %r; declare one of: %s'%(key,', '.join(sorted(vocabulary))))
        option='--'+key.replace('_','-')
        if isinstance(value,bool):
            if vocabulary[key]=='value':raise ValueError('Title build selection %s needs a value, not a boolean'%key)
            if value:result.append(option)
            elif vocabulary[key]=='flag':result.append('--no-'+key.replace('_','-'))
            # A plain switch is off unless declared on.
        else:
            if vocabulary[key]!='value':raise ValueError('Title build selection %s is a boolean'%key)
            result += [option,str(value)]
    return result


def vocabulary(parser,excluded=()):
    names={}
    for action in parser._actions:
        if not action.option_strings or action.dest=='help' or action.dest in excluded:continue
        names[action.dest]=('flag' if isinstance(action,argparse.BooleanOptionalAction) else
            'switch' if isinstance(action,argparse._StoreTrueAction) else 'value')
    return names


def host_keywords(selections):
    """Validate declared selections against the host build options."""
    import recompcore_build
    selections={key:value for key,value in selections.items() if key not in GENERATED_SELECTIONS}
    parser=argparse.ArgumentParser(prog='title.json build.selections',add_help=False,exit_on_error=False)
    recompcore_build.add_selection_arguments(parser)
    names=vocabulary(parser)
    for key in selections:
        if key in recompcore_build.SELECTION_EXCLUDED:
            raise ValueError('Title build selection %r belongs to the build entry, not the title'%key)
        if key not in RULES:
            raise ValueError('Unknown title build selection %r; declare one of: %s'%(key,', '.join(sorted(RULES))))
    arguments=argv(selections,names)
    try:
        parsed=parser.parse_args(arguments)
    except (argparse.ArgumentError,SystemExit) as error:
        raise ValueError('Invalid title build selection: %s'%error) from None
    return recompcore_build.selection_keywords(parsed)


def renderer_recipe_selection(profile,selections):
    """The selected renderer mode's recipe ABI for a title build, from the
    renderer's own selector; None when that mode has no portable recipes."""
    from recompcore_build import renderer_recipe_contract
    if profile['build']['recipe'] in ('function-native','firmware-native'):
        options=host_keywords(selections)
    else:
        # Block-native exposes no frame-packet or game-state selection. Its
        # Aurora default is the retail renderer without frame packets.
        options={'graphics':selections.get('graphics','aurora'),
                 'render_pipeline':selections.get('render_pipeline','auto')}
    return renderer_recipe_contract(function_native=profile['build']['recipe']=='function-native',**options)


def block_argv(selections,parser):
    """Forward declared selections to the block-native entry's own options."""
    for key in selections:
        if key in GENERATED_SELECTIONS:
            raise ValueError('Title build selection %s applies to the function-native recipe'%key)
        if key not in RULES and key!='memory_mode':
            raise ValueError('Unknown title build selection %r for the block-native recipe'%key)
    return argv(selections,vocabulary(parser,('framework','profile','work_root','cache','disc','bios','jobs',
        'quality','development','dsp_aot_dir')))


def verify(selections,host,generated=None):
    """Return each declared selection as built; fail on anything not honoured."""
    honoured={}
    failures=[]
    for key,value in selections.items():
        if key=='memory_mode' or key in GENERATED_SELECTIONS:
            continue
        rule=RULES.get(key)
        if rule is None:
            failures.append('%s has no receipt rule'%key)
            continue
        actual,expected=rule(host,value)
        if actual!=expected:
            failures.append('%s declared %r, built %r'%(key,value,actual))
        honoured[key]=actual
    if generated is not None:
        configuration=host['configuration']
        options=generated.get('options',{})
        for name,wanted in generated.get('declared',{}).items():
            built=bool(options.get(name))
            if name=='native_thp_video':built=built and bool(configuration.get('native_thp_video'))
            # The generated manifest records what the compiler emitted.
            if name=='native_instruction_state' and generated.get('instruction_state')!=built:
                failures.append('%s generated %r, manifest %r'%(name,built,generated.get('instruction_state')))
            if built!=wanted:failures.append('%s declared %r, built %r'%(name,wanted,built))
            honoured[name]=built
    if failures:
        raise ValueError('The build did not honour the title declaration: '+'; '.join(failures))
    return honoured


# Engine-resolved selections whose effective value and origin every title
# receipt records, whether or not the title declares them.
RESOLVED=('gx_copies',)


def resolved(selections,host,overridden=None):
    """Each RESOLVED selection as built, and where its value came from:
    the build entry (override), title.json (declared) or the engine default."""
    result={}
    for key in RESOLVED:
        built=RULES[key](host,'auto')[0]
        value=selections.get(key,'auto')
        source=('override' if overridden and key in overridden else
                'declared' if value!='auto' else 'default')
        result[key]={'value':built,'source':source}
        if key=='gx_copies':result[key]['host_source']=host['configuration'].get('gx_copies_source')
    return result


def receipt(selections,honoured,generation_declared,overridden=None,host=None):
    result={'declared':dict(selections),'generation':dict(generation_declared),'honoured':dict(honoured)}
    if overridden:result['overrides']=dict(overridden)
    if host is not None:result['resolved']=resolved({**selections,**(overridden or {})},host,overridden)
    return result
