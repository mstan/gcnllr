#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The engine-owned GameCube title entry."""
import argparse,json,sys
from pathlib import Path
import title_runtime

def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--title',type=Path,required=True,help='Consumer title.json')
    sub=parser.add_subparsers(dest='command',required=True)
    add=sub.add_parser('add',help='Create a title from the engine template and supplied profile data')
    add.add_argument('--output',type=Path,required=True)
    build=sub.add_parser('build')
    build.add_argument('--work-root',type=Path,required=True)
    build.add_argument('--boot',choices=('hle','ipl'),help='Disc boot provider (default: title policy, normally hle)')
    build.add_argument('--bios',type=Path,help='Original firmware for --boot ipl or the GameCube Menu')
    build.add_argument('--disc',type=Path)
    build.add_argument('--jobs',type=int,default=2)
    build.add_argument('--quality',choices=('quick','release'),default='quick')
    build.add_argument('--cache',type=Path)
    build.add_argument('--firmware-native',type=Path,help='Reuse original verified firmware generation')
    build.add_argument('--development',action='store_true')
    build.add_argument('--object-cache',type=Path,help='Shared ccache directory for compiled objects, reusable across work roots (default: $GCNLLR_OBJECT_CACHE; none)')
    build.add_argument('--object-cache-size',help='Object cache size bound, e.g. 20G (default: $GCNLLR_OBJECT_CACHE_SIZE or 20G)')
    build.add_argument('--selection',action='append',metavar='NAME=VALUE',
        help='Replace one title build selection for this build (recorded; not releasable)')
    package=sub.add_parser('package')
    package.add_argument('--work-root',type=Path,required=True)
    package.add_argument('--output',type=Path,required=True)
    package.add_argument('--purpose',choices=('release','review','prerelease'),default='release')
    annotations=sub.add_parser('annotations',help='Export pinned decomp structure without a game build')
    annotations.add_argument('--work-root',type=Path,required=True,help='Prepared original DOL/REL inputs')
    annotations.add_argument('--checkout',type=Path,required=True,help='Clean pinned decomp checkout')
    annotations.add_argument('--output',type=Path,required=True)
    play=sub.add_parser('play')
    play.add_argument('--bios',type=Path)
    for name in ('work-root','profile'):
        play.add_argument('--'+name,type=Path,required=True)
    play.add_argument('--disc',type=Path)
    play.add_argument('--port',type=int,default=0)
    play.add_argument('--background',action='store_true')
    play.add_argument('--no-diagnostics',action='store_true')
    play.add_argument('--no-fit-to-screen',action='store_true')
    play.add_argument('--title-mod', action='append', default=[], help='Enable a declared title mod by ID')
    play.add_argument('--widescreen-aspect',choices=('fit','16:9','21:9','32:9'),default='fit')
    ports=play.add_mutually_exclusive_group()
    ports.add_argument('--handheld-mask',type=int,choices=range(16),help='Local GBA ports (bit 0 = Player 1)')
    ports.add_argument('--solo-pad',action='store_const',dest='handheld_mask',const='pad',help='Standard controller on port 1 only')
    play.add_argument('--gba-rom',type=Path)
    play.add_argument('--gba-game', nargs=3, action='append', metavar=('PORT','ROM','SAVE'))
    play.add_argument('--reader-card',type=Path)
    play.add_argument('--handheld-scale',type=int,choices=(1,2,3,4),default=1)
    play.add_argument('--handheld-interpolation',action='store_true')
    play.add_argument('--handheld-aspect',choices=('off','fit','16:9','21:9','32:9'),default='fit')
    play.add_argument('--efb-scale',type=int)
    play.add_argument('--interpolation-fps',type=int,default=0)
    play.add_argument('--keyboard-mouse')
    play.add_argument('--cards',nargs=2)
    play.add_argument('--netplay',nargs=6)
    play.add_argument('--netplay-handhelds',choices=('mine','all'))
    play.add_argument('--netplay-pipe',nargs=2,type=int,metavar=('INPUT','OUTPUT'),
        help='Inherited pipe handles the launcher relays this match over (online ICE)')
    play.add_argument('--netplay-aspect',choices=('4:3','16:9','21:9','32:9'),default='16:9')
    play.add_argument('--no-recipe-seed',action='store_true',
        help='Start without the title graphics recipe seed (cold renderer cache checks)')
    replay=sub.add_parser('replay',help='Replay a recorded Gameplay Diagnostics session and verify every field')
    replay.add_argument('--session',type=Path,required=True,help='A Play session directory holding replay/')
    replay.add_argument('--work-root',type=Path,required=True)
    replay.add_argument('--profile',type=Path,required=True,
        help='A new profile directory for the replay (never the recording player\'s)')
    replay.add_argument('--bios',type=Path,help='Original IPL (default: the one the recording used)')
    replay.add_argument('--disc',type=Path,help='Original disc (default: the one the recording used)')
    replay.add_argument('--until-field',type=int,help='Stop after this field')
    replay.add_argument('--paced-from-field',type=int,help='Unpaced and muted before this field, normal from it')
    replay.add_argument('--verify-full',action='store_true',help='Log full MEM1/ARAM block digests per field')
    replay.add_argument('--inputs-only',action='store_true',
        help='Play the recorded inputs on a different build: accept a BUILD/MODS difference with one warning, '
             'report the first divergence once and continue (exit 3 when it diverged)')
    replay.epilog=('exit status: 0 complete, 1 runtime failure, 2 refused/corrupt/diverged, '
                   '3 inputs-only replayed with divergence, 4 incomplete (stopped before the recording ended), '
                   '5 could not start')
    replay.add_argument('--hidden',action='store_true')
    replay.add_argument('--mute',action='store_true')
    replay.add_argument('--unpaced',action='store_true')
    replay.add_argument('--empty-render-cache',action='store_true',
        help='Do not copy the recipe seed into the replay\'s new renderer cache')
    args=parser.parse_args(argv)
    if args.command=='add':
        from shared_tools import ROOT
        sys.path.insert(0,str(ROOT))
        from title_template import create
        print(create(args.title,args.output,'gamecube'));return 0
    if args.command=='build':
        if args.jobs<1:parser.error('--jobs must be positive')
        from title_build import build
        profile=json.loads(args.title.read_text(encoding='utf-8'))
        if profile.get('input',{}).get('kind','disc')=='disc' and args.disc is None:parser.error('--disc is required by this title')
        from title_selections import overrides
        try:selections=overrides(args.selection)
        except ValueError as error:parser.error(str(error))
        print(build(args.title,args.disc.resolve() if args.disc else None,args.bios.resolve() if args.bios else None,args.work_root,args.jobs,args.quality,args.cache,args.firmware_native,boot=args.boot,development=args.development,selections=selections,object_cache=args.object_cache,object_cache_size=args.object_cache_size))
        return 0
    if args.command=='package':
        from title_package import package
        print(package(args.title,args.work_root,args.output,purpose=args.purpose));return 0
    if args.command=='annotations':
        from decomp_overlay import load,export
        profile=json.loads(args.title.read_text(encoding='utf-8'))
        if not profile.get('annotation_commit'):raise SystemExit('This title declares no decompilation to export')
        print(export(profile,load(profile,args.work_root,args.checkout),args.output));return 0
    if args.command=='play':
        import os
        mask = 0
        for port,rom,save in args.gba_game or []:
            if port not in ('1','2','3','4') or mask & (1 << (int(port)-1)):
                parser.error('Select one cartridge per GBA port.')
            mask |= 1 << (int(port)-1)
            os.environ['GCNLLR_GAME_'+port] = rom
            os.environ['GCNLLR_GAME_'+port+'_SAVE'] = save
        if mask:
            if args.netplay or args.handheld_mask is not None or args.gba_rom:
                parser.error('Cartridges require local play with individual GBA ports.')
            args.handheld_mask = mask
        for key, path in [('GCNLLR_GBA_ROM', args.gba_rom), ('GCNLLR_READER_CARD', args.reader_card)]:
            if path:
                os.environ[key] = str(path.resolve())
            else:
                os.environ.pop(key, None)
    if args.command=='replay':
        title_runtime.configure(args.title)
        try:
            return title_runtime.replay(args.work_root.resolve(),args.bios.resolve() if args.bios else None,
                args.disc.resolve() if args.disc else None,args.profile,args.session,
                until_field=args.until_field,paced_from_field=args.paced_from_field,
                verify_full=args.verify_full,hidden=args.hidden,mute=args.mute,unpaced=args.unpaced,
                empty_render_cache=args.empty_render_cache,inputs_only=args.inputs_only)
        except (OSError,ValueError,RuntimeError,KeyError) as error:
            print(f'Replay could not start: {error}',file=sys.stderr);return title_runtime.REPLAY_NOT_STARTED
    if args.port and not 1024<=args.port<=65535:parser.error('Invalid development port')
    title_runtime.configure(args.title)
    return title_runtime.play(args.work_root.resolve(),args.bios.resolve() if args.bios else None,args.disc.resolve() if args.disc else None,
        args.profile.resolve(),args.port,background=args.background,
        diagnostics=not args.no_diagnostics,fit_to_screen=not args.no_fit_to_screen,
        title_mods=args.title_mod,
        efb_scale=args.efb_scale,interpolation_fps=args.interpolation_fps,
        keyboard_mouse=args.keyboard_mouse,cards=args.cards,netplay=args.netplay,netplay_handhelds=args.netplay_handhelds,netplay_pipe=args.netplay_pipe,
        widescreen_aspect=args.widescreen_aspect,handheld_aspect=args.handheld_aspect,
        handheld_mask=args.handheld_mask,handheld_scale=args.handheld_scale,handheld_interpolation=args.handheld_interpolation,netplay_aspect=args.netplay_aspect,
        recipe_seed=not args.no_recipe_seed)

if __name__=='__main__':raise SystemExit(main())
