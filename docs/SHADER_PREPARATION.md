# Automatic graphics preparation

Normal Play prepares known pipelines before the machine starts, retains the
player's learned recipes and device cache, and uses a prepared general shader
while an unseen supported retail shader compiles. This is shared renderer
behavior. There is no player strategy setting or shader mod to enable.

Title repositories supply data through `application.pipeline_manifest`:

```json
"pipeline_manifest": "shaders/pipelines.json"
```

The manifest identifies the original disc ID, revision and SHA256 and records
the complete renderer recipe ABI, including disabled recipe types. Its portable
rows contain pipeline configurations and encounter order, without machine paths
or compiled driver blobs. Export observed caches through the shared tool:

```text
python gcnllr/tools/pipeline_cache.py export shaders/pipelines.json CACHE.db --title title.json
```

Several cache inputs may be merged in one export. Mixed configuration versions
are rejected unless the maintainer explicitly drops older versions. A conflicting
configuration for the same key is rejected. The manifest and its rows are the
reproducible recipe identity; the compiled database is not, because SQLite
records the writing library's version in its header. Package receipts record
`recipe_sha256` (the manifest) and `rows_sha256` (canonical rows) beside the
database `sha256`:

```text
python gcnllr/tools/pipeline_cache.py compile shaders/pipelines.json initial_pipeline_cache.db --title title.json
```

The renderer owns `native/gx/recipe_abi.json` and its variant data/selector.
The selector resolves the actual render pipeline and packet configuration;
CMake writes `gcnllr-services/renderer-recipe-abi.json` and checks the selected
versions and sizes against the compiled types. Build receipts snapshot that
configured contract and reject metadata changes during compilation. Each
renderer mode (retail with frame packets, retail, packet) has its own versions
and sizes. `export`, `compile --title` and `merge-profile` resolve the contract
of the title's selected renderer mode with the build's selector; `--selection
NAME=VALUE` replaces a title selection as on the build entry, and
`--runtime-abi FILE` names a renderer-produced contract explicitly. `compile`
without `--title` uses the pinned core's default contract. Exports record the
mode as `renderer_recipe_variant`. A manifest without it predates the field,
when export wrote only the default mode, and belongs to `retail-frame-packets`.

Building or playing another renderer mode than the manifest's (for example
`--selection render_pipeline=packet`, `gx_frame_packets=false` or
`graphics=software`) proceeds without a seed and prints one notice. A manifest
whose contract differs for the same mode is stale and fails. Title builds record
the actual built contract, its mode and every mode's contract in the host
receipt (`renderer_recipe_variants`), so Play, including a staged launcher that
carries no renderer sources, never runs the renderer's selector. Packaging
validates against that receipt, including legacy database seeds. A layout or
shader-semantics change requires a renderer version bump and a fresh export;
incompatible rows cannot ship inert.
Exports always use LF. Pin `shaders/pipelines.json text eol=lf` in each title's
`.gitattributes` so checkout and commit retain the same manifest hash.

Merge a profile's matching learned store into the existing title manifest with:

```text
python gcnllr/tools/pipeline_cache.py merge-profile shaders/pipelines.json PROFILE --title title.json
```

The command reads the profile store without modifying it, preserves existing
manifest rows and keeps the earliest encounter for identical recipes. Only the
store matching the renderer's complete ABI is selected. Development Play also
exports `learned-recipes.json` into the session directory after the runtime
exits. These portable files can be supplied alongside an existing manifest to
`export`; player builds do not write this development export.

Packaging performs this conversion automatically and places the resulting
`initial_pipeline_cache.db` beside the native runtime. Source Play derives its
seed automatically in the writable profile. Legacy `application.pipeline_cache`
declarations remain supported in source, staged-launcher and packaged Play;
Play applies the same row ABI check as packaging, and a database whose rows fit
another renderer mode is skipped with a notice. A title declares one format at
a time.
If the compiled seed is missing from a package, Play continues with the
renderer and the player's learned store. It does not try to open title sources.

The renderer owns recipe compatibility. It separates stores by the version and
size of every compiled recipe type, including types absent from a seed. A new
store inherits compatible committed rows from previous stores using SQLite,
including retained WAL data. The launcher holds the profile lock. Manifest
updates keep learning in the same compatible store; older ABI stores remain
available for downgrades. Device blobs remain separate under Dawn's cache keys.
Changes to a recipe's layout or generated shader semantics must bump its version.

Known configurations and their general-shader fixed-function states finish
preparation before initialization returns. Recipes store a canonical sample
count; loading prepares the current MSAA count and single-sample offscreen
targets by their actual named configuration members. Learned general variants
are restored too, except early-depth, depth-only prepass and Z-texture variants
while that emulation is off: the loader counts them in its one-line recipe
summary and leaves them in the store. Shader modules and layouts are shared across raster states.
The shared common-state catalog is generated from explicitly supplied title
manifests with the core's `native/gx/generate_common_states.py`; regenerate it
when adding a title's manifest. It currently includes Melee's known raster
states. A runtime with no manifest still prepares these common states and an
initial state with ordinary blend factors. A new fixed-function state may need
preparation at first use, so a manifest alone is not an exhaustive guarantee.

The retail fallback borrows the existing native GXCore vertex/material planner
and general shader. The retail owner still supplies its live GPU textures,
mapped projection/raster, and exact batch indices. Specialized compilation is
asynchronous only when that caller can supply a correct fallback. A refusal
retains the exact specialized pipeline, which may block. No draw is discarded
to conceal compilation (the one skip, for a material nothing can draw, is
described below). Fallback coverage must be qualified against the current
renderer; the existence of a manifest does not establish total coverage.
The retail general path supports lighting without normal attributes, normalized
texgen and post matrices, all eight UVs, indexed and expanded line/point draws,
overlays, supported logic mappings, polygon offsets and destination alpha where
the device supports dual-source blending. General draws use the specialized
shader's depth semantics: late Z with no early-depth prepass and no Z-texture
depth. The general early-Z and Z-texture emulation stays compiled but off
(`retail_general_depth_emulation` in `native/gx/retail_fallback_api.hpp`) until
the specialized generator gains both, so neither is a refusal today.

Counted refusals (`fallback_refusal` reasons) that keep the exact specialized
shader, which may block: destination alpha without dual-source blending
(`dst_alpha`); logic operations other than CLEAR, COPY, NOOP, AND, OR and XOR (`logic`;
the last three use blend equations exact at zero and full-scale channels);
expanded lines or points that also carry real TEX5/TEX6 (`high_uv`); draws
without an original-input fallback scope (`no_fallback_scope`); little-endian
or missing indexed arrays (`array_endian`, `array_missing`); planner,
unresolved-constant, texgen-form and index failures (`draw_plan`,
`constants_unresolved`, `texgen_unsupported`, `index_payload`); and staging
capacity (`staging_capacity`). Refusals retain the draw and its exact shader; they
are never hidden by pacing changes.

Configurations the specialized builder cannot create (it would abort the
process) are never requested from it, queued or blocking. The general path
draws them, counted as `fallback_draw` with `specialized: unsupported`. When
the general path refuses one of them for any reason above, nothing can draw it:
that draw is skipped, the only draw the retail renderer skips on purpose. Each
skipped draw counts two `fallback_refusal` reasons, the general path's own
reason and `specialized_unsupported`; the first draw of each such material
(up to 256 materials) also records both as hitch events keyed by the material
and logs one error line. Configurations with an enum or index no renderer can
use (recipe rows the loader skips as invalid) still request the specialized
builder.

Known general-versus-specialized differences that are not refusals: the
general shader evaluates TEV combiners and the alpha test in integer hardware
precision while the specialized shader uses floating point, and the two derive
fog depth separately. A cold draw on the general path and the same draw after
its specialized pipeline is ready can therefore differ by rounding at colour,
alpha-test and fog edges.

Compile requests promote blocking work into an urgent lane. During preparation
the worker count is derived from available hardware threads; during gameplay
background workers use lower Windows priority, with a portable no-op on other
systems. Cache maintenance runs after draw waiters are woken. Driver blobs have
a bounded decoded-memory cache and a bounded batched writer; driver/device keys
remain Dawn's own and are separate from portable recipe state.

Every build retains a bounded hitch-event and per-field cost ring without an
environment variable. At exit, including a failure after the renderer started,
the runtime writes `hitches.json` and `frame-costs.json` into the session
directory the launcher names (`GCNLLR_SESSION_DIRECTORY`), each through a
pending file and a rename. Pipeline waits include exact fallback reasons;
worker records include queue and compile time. A `dropped_frame` event records
a display copy overwritten in a scanned framebuffer before any scanout showed
it; a title showing each image for two fields records none.

`frame-times.csv` (host present times) is written only when the launcher sets
`GCNLLR_FRAME_TIMES`: `title.py play` does unless `--no-diagnostics` is given. `tools/hitch_report.py SESSION
--output REPORT.json` measures intervals from it, or from the field scanout
times in `frame-costs.json` when it is absent, and adds per-field phase costs,
disc I/O, draws and copies. It excludes the gap before the first game scanout,
classifies an interval as loading when explicit `--loading` ranges say so or
every field it covers drew nothing and completed no copy, reports audio throttle
separately as pacing, and marks intervals older than the retained event ring
as evicted with the retained window in seconds. Anything else over 25 ms is
attributed to blocking events or named unattributed.

Static discovery should use a known material/setup format. It must not become
an exhaustive disc scan. Material systems can construct their TEV expressions
from runtime shadow, toon, texture and render-mode state; their stored material
descriptors do not enumerate all reachable pipeline configurations. Capture those
states with the normal developer input/scene tools and retain the general path
for configurations outside the catalog.

For qualification, force the general path in an optimized development candidate
using `GCNLLR_VALIDATE_GENERAL_SHADER` before preparing the warm catalog. This
diagnostic is compiled out of player builds. Keep the basic check proportionate,
then prepare an owner playtest. Correct pictures and the owner's experience of
first-use hiccups determine acceptance; a numerical coverage percentage or cold/
warm statistics campaign is not a gate. Existing `GCNLLR_GX_PROFILE` diagnostics
remain available to explain a concrete reported hitch. Keep native game fields
distinct from interpolated host presents when interpreting them.
