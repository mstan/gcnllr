# Decompilation annotation overlays

The shared title generator can overlay pinned DTK metadata on native source.
Set `annotation_overlay: true` in the title profile. The existing
`annotation_repository`, `annotation_commit` and `annotation_config` identify
the source. Function discovery continues to use the compiler's existing symbol
reader; the overlay adds names, declared code/data sections, symbol extents and
source-unit ranges. It never substitutes decompiled C for original code.

To export annotations from already prepared original inputs without compiling:

```powershell
python gcnllr/tools/title.py --title title.json annotations --work-root WORK --checkout third_party/DECOMP --output WORK/annotations
```

The importer requires a clean exact checkout, the title's original DOL SHA-256,
the prepared disc/REL identities, and each object's SHA-1 from the decomp config.
Ranges must fit the original code, data or BSS sections. REL records retain the
module ID, section index and offset; compiler-local addresses are used only to
place comments on generated bodies. Source names are compilation-unit mappings,
not proof that each C implementation matches. A symbol without a containing
declared source range retains an empty source list.

Exports are generated in the build tree: an index with provenance and per-module
JSON containing symbols, section classifications and compilation units. Future
native generation also writes `decomp-overlay.json` alongside each module and
readable comments above generated function bodies. No instruction text, game
bytes, generated guest code or analysis databases belong in the repository.
The original input remains read-only. A source-only annotation update does not
require a new player build or release.

The importer supports DTK's object/hash/symbols/splits declarations, section
types and source ranges. It deliberately rejects unfamiliar records instead of
silently inferring executable code, structure layouts or matching status.

## Titles without a decompilation

A decompilation is optional. When `annotation_repository`, `annotation_commit`
and `annotation_config` are absent, the build runs
`dolrecomp discover-functions` on the original DOL. This recovers function
extents, CodeWarrior switch tables and register save/restore helpers into a
symbol map in the same format, and function-native generation consumes it
unchanged. The map is derived from the player's DOL and the pinned compiler,
and is cached in the work root. Nothing from it is committed.

Against the Super Mario Sunshine decompilation, discovery recalls 99.97% of
function starts with 99.64% precision and gives identical extents for 99.92%
of the functions both maps share. A branch into code that no recovered
function covers stays an unbound edge and runs through the counted
interpreter fallback. Discovery covers the DOL only, so a title with RELs
still needs a decompilation symbol map. `annotation_overlay` requires a
decompilation.
