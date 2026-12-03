# gcnllr

GameCube engine with a shared native title build, recomp-ui launcher and
packager. Titles supply their original-image identity, data and hook bodies.
Missing native CPU instructions, entries or changed live code continue through
the counted interpreter, then return at a verified native function. Function
ABI 4 publishes the complete register bank and checks each live function;
regenerate DOL and REL sources together. Player diagnostic histories and
listeners are off; development builds enable them explicitly.
Windows launchers include everything needed to start a prepared title.

Use `tools/title.py --title PATH/title.json build --disc ORIGINAL.iso --bios
FIRMWARE --work-root WORK --cache SHARED_CACHE`. The engine owns preparation,
source fetching and compilation. Add `--quality release` for optimized output;
`package --work-root WORK --output OUTPUT` stages the title. `add --output NEW`
creates a title from supplied profile data and the engine template.

The default CMake product is `player`; the maintained LLE floor is explicitly
`-DGCNLLR_PROFILE=lle` (`tools/gcnllr.py build-lle` for its existing CLI).
Native services, compiled guest code and interpreted fallback have distinct
reports. This is not a claim of complete console or title coverage.

Imported licenses and attribution remain in [THIRD_PARTY.md](THIRD_PARTY.md).
No firmware, disc data, generated guest source or native saves are committed.
