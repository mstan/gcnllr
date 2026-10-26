# SPDX-License-Identifier: MIT
"""Hidden DisplayApi2 contract using actual SDL rendered-backbuffer pixels."""
import argparse
import ctypes as c
import _ctypes
import json
import os
from pathlib import Path
import subprocess
import sys
import threading

class Config(c.Structure):
    _fields_=[('abi',c.c_uint32),('title',c.c_char_p),('data',c.c_char_p),('cache',c.c_char_p),('hidden',c.c_uint32)]
class Pad(c.Structure):
    _fields_=[('buttons',c.c_uint32),('axes',c.c_uint8*6)]
class Status(c.Structure):
    _fields_=[('published',c.c_uint64),('presented',c.c_uint64),('coalesced',c.c_uint64),
        ('failed',c.c_uint32),('quit',c.c_uint32),('pad',Pad),('readback_ready',c.c_uint32),('sample_argb',c.c_uint32*3)]
START=c.CFUNCTYPE(c.c_int,c.POINTER(Config))
PUBLISH=c.CFUNCTYPE(c.c_int,c.POINTER(c.c_uint8),c.c_uint32,c.c_uint32,c.c_uint32)
STATUS=c.CFUNCTYPE(None,c.POINTER(Status))
STOP=c.CFUNCTYPE(None)
class Api(c.Structure):
    _fields_=[('abi',c.c_uint32),('start',START),('publish',PUBLISH),('status',STATUS),('stop',STOP)]

def windows_images():
    kernel=c.windll.kernel32
    kernel.K32EnumProcessModules.argtypes=[c.c_void_p,c.POINTER(c.c_void_p),c.c_uint32,c.POINTER(c.c_uint32)]
    kernel.K32EnumProcessModules.restype=c.c_bool
    kernel.GetModuleFileNameW.argtypes=[c.c_void_p,c.c_wchar_p,c.c_uint32]
    kernel.GetModuleFileNameW.restype=c.c_uint32
    modules=(c.c_void_p*1024)();needed=c.c_uint32()
    assert kernel.K32EnumProcessModules(c.c_void_p(-1),modules,c.sizeof(modules),c.byref(needed))
    assert needed.value<=c.sizeof(modules)
    loaded=[]
    for module in modules[:needed.value//c.sizeof(c.c_void_p)]:
        path=c.create_unicode_buffer(32768)
        assert kernel.GetModuleFileNameW(module,path,len(path))
        loaded.append(path.value)
    assert not any('webgpu_dawn' in Path(path).name.lower() for path in loaded)
    return loaded

def check(library):
    # No audio reaches speakers. Initializing an independent audio reference
    # makes an accidental global SDL_Quit observable after presenter stop.
    os.environ['SDL_AUDIO_DRIVER']='dummy'
    directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    sdl=c.CDLL(str(library.parent/('SDL3.dll' if os.name=='nt' else 'libSDL3.so')))
    sdl.SDL_InitSubSystem.argtypes=[c.c_uint32];sdl.SDL_InitSubSystem.restype=c.c_bool
    sdl.SDL_QuitSubSystem.argtypes=[c.c_uint32]
    sdl.SDL_WasInit.argtypes=[c.c_uint32];sdl.SDL_WasInit.restype=c.c_uint32
    sdl.SDL_GetCurrentAudioDriver.restype=c.c_char_p
    sdl.SDL_GetWindows.argtypes=[c.POINTER(c.c_int)];sdl.SDL_GetWindows.restype=c.POINTER(c.c_void_p)
    sdl.SDL_free.argtypes=[c.c_void_p]
    sdl.SDL_GetWindowTitle.argtypes=[c.c_void_p];sdl.SDL_GetWindowTitle.restype=c.c_char_p
    sdl.SDL_GetWindowFlags.argtypes=[c.c_void_p];sdl.SDL_GetWindowFlags.restype=c.c_uint64
    sdl.SDL_SetWindowSize.argtypes=[c.c_void_p,c.c_int,c.c_int];sdl.SDL_SetWindowSize.restype=c.c_bool
    sdl.SDL_GetRenderer.argtypes=[c.c_void_p];sdl.SDL_GetRenderer.restype=c.c_void_p
    sdl.SDL_GetRendererName.argtypes=[c.c_void_p];sdl.SDL_GetRendererName.restype=c.c_char_p
    assert sdl.SDL_InitSubSystem(0x10)
    assert sdl.SDL_GetCurrentAudioDriver()==b'dummy'
    dll=c.CDLL(str(library))
    dll.gcnllr_display_get_api.argtypes=[c.c_uint32];dll.gcnllr_display_get_api.restype=c.POINTER(Api)
    dll.gcnllr_sdl_display_identity_v1.restype=c.c_char_p
    assert dll.gcnllr_sdl_display_identity_v1()==b'sdl3-display2-owner-yuy2-v1'
    assert not dll.gcnllr_display_get_api(1) and not dll.gcnllr_display_get_api(999)
    api=dll.gcnllr_display_get_api(2).contents;assert api.abi==2
    user32=c.windll.user32 if os.name=='nt' else None
    if user32:user32.GetForegroundWindow.restype=c.c_void_p
    foreground=user32.GetForegroundWindow() if user32 else None
    desktop_unchanged=[True]
    def focus():
        if not user32:return
        current=user32.GetForegroundWindow()
        pid=c.c_uint32()
        user32.GetWindowThreadProcessId.argtypes=[c.c_void_p,c.POINTER(c.c_uint32)]
        user32.GetWindowThreadProcessId(current,c.byref(pid))
        assert pid.value!=os.getpid(),'Hidden test process became foreground'
        # The user may change other desktop windows during unattended work.
        desktop_unchanged[0]&=current==foreground
    def state():
        value=Status();api.status(c.byref(value));return value
    def windows():
        count=c.c_int();items=sdl.SDL_GetWindows(c.byref(count))
        result=[items[i] for i in range(count.value)] if items else []
        sdl.SDL_free(items);return result
    title=b'GameCube display contract'
    config=Config(2,title,None,None,1)
    source=(c.c_uint8*4)(16,128,235,128)
    assert not api.publish(source,2,1,4) and not api.start(None)
    bad=Config(999,title,None,None,1);assert not api.start(c.byref(bad))
    samples=[];renderer=None;started=False;loaded_modules=[]
    try:
        for cycle in range(2):
            assert api.start(c.byref(config));started=True
            assert not api.start(c.byref(config))
            active=[window for window in windows() if sdl.SDL_GetWindowTitle(window)==title]
            assert len(active)==1
            window=active[0];flags=sdl.SDL_GetWindowFlags(window)
            assert flags&8 and flags&32 # Hidden and resizable.
            renderer=sdl.SDL_GetRendererName(sdl.SDL_GetRenderer(window)).decode()
            focus()
            assert not state().readback_ready and not state().failed
            width,height,stride=384,240,784
            # Independent known studio-range pairs. Poisoned row padding must
            # never become displayed pixels, including after a texture resize.
            row=bytes([16,128,16,128])*64+bytes([235,128,235,128])*64+bytes([81,90,81,240])*64+bytes([0xa5])*16
            frame=(c.c_uint8*(stride*height)).from_buffer_copy(row*height)
            assert api.publish(frame,width,height,stride)
            observed=state()
            expected=[0xff000000,0xffffffff,0xffff0000]
            assert observed.readback_ready and list(observed.sample_argb)==expected,[hex(v) for v in observed.sample_argb]
            assert observed.published==observed.presented==1 and observed.coalesced==0
            assert observed.pad.buttons==0 and list(observed.pad.axes)==[128]*4+[0]*2
            samples.append(list(observed.sample_argb))
            c.memset(frame,0x55,len(frame))
            assert list(state().sample_argb)==expected # Borrowed source is gone.
            for w,h,pitch in [(0,1,4),(2,0,4),(3,1,6),(2050,1,4100),(2,2049,4),
                (2,1,3),(2,1,16385),(0xfffffffe,1,0xffffffff),(2,0xffffffff,4)]:
                assert not api.publish(source,w,h,pitch),(w,h,pitch)
            assert not api.publish(None,2,1,4)
            assert state().published==1 and not state().failed
            rejected=[]
            def foreign():
                other=Status();rejected.append(api.publish(source,2,1,4));api.status(c.byref(other))
                rejected.append(other.failed);api.stop()
            worker=threading.Thread(target=foreign);worker.start();worker.join(timeout=5)
            assert not worker.is_alive() and rejected==[0,1]
            assert not state().failed and state().published==1
            assert sdl.SDL_SetWindowSize(window,640,360)
            assert api.publish(source,2,1,4)
            resized=list(state().sample_argb)
            # The center lies exactly on a nearest-sampling texel boundary;
            # SDL backends may choose either neighbor. Interior samples must
            # still prove both distinct Y bytes were decoded and rendered.
            assert resized[0]==0xff000000 and resized[2]==0xffffffff
            assert resized[1] in (0xff000000,0xffffffff),[hex(v) for v in resized]
            blue=(c.c_uint8*4)(41,240,41,110)
            assert api.publish(blue,2,1,4)
            assert list(state().sample_argb)==[0xff0000ff]*3
            samples.append(list(state().sample_argb))
            mixed=(c.c_uint8*4)(100,150,100,180)
            assert api.publish(mixed,2,1,4)
            assert list(state().sample_argb)==[0xffb52f8e]*3
            samples.append(list(state().sample_argb))
            assert not state().failed and state().published==state().presented==4
            if os.name=='nt':loaded_modules=windows_images()
            api.stop();started=False;api.stop()
            assert not api.publish(source,2,1,4)
            assert not [w for w in windows() if sdl.SDL_GetWindowTitle(w)==title]
            assert sdl.SDL_WasInit(0x10)==0x10 and sdl.SDL_GetCurrentAudioDriver()==b'dummy'
            assert sdl.SDL_WasInit(0x20)==0
            focus()
    finally:
        if started:api.stop()
        sdl.SDL_QuitSubSystem(0x10)
        if os.name=='nt':_ctypes.FreeLibrary(dll._handle)
        if directory:directory.close()
    return {'result':'passed','abi':2,'identity':'sdl3-display2-owner-yuy2-v1','renderer':renderer,
        'actual_sdl_render_readback':True,'samples_argb':[[f'{v:08x}' for v in row] for row in samples],
        'poisoned_stride_padding':True,'source_and_window_resize':True,'independent_audio_preserved':True,
        'invalid_geometry_and_lifecycle':True,'foreign_thread_rejected':True,'hidden_neutral_input':True,
        'focus_preserved':bool(user32),'cycles':2,
        'external_desktop_unchanged':desktop_unchanged[0],
        'process_modules_after_render':sorted(set(loaded_modules)),
        'qualification':'Hidden standalone SDL 2D presenter only; visible input, integrated boot/title and performance unqualified'}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library',type=Path,required=True);parser.add_argument('--out',type=Path)
    parser.add_argument('--worker',action='store_true',help=argparse.SUPPRESS)
    args=parser.parse_args()
    if not args.worker:
        argv=[sys.executable,str(Path(__file__).resolve()),'--library',str(args.library.resolve()),'--worker']
        if args.out:argv+=['--out',str(args.out.resolve())]
        subprocess.run(argv,check=True,timeout=35,creationflags=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0));return
    result=check(args.library.resolve())
    if args.out:args.out.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(result),flush=True)

if __name__=='__main__':main()
