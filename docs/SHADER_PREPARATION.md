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
configuration for the same key is rejected. Build/package data stays reproducible:

```text
python gcnllr/tools/pipeline_cache.py compile shaders/pipelines.json initial_pipeline_cache.db --title title.json
```

The renderer owns `native/gx/recipe_abi.json` and its variant data/selector.
The selector resolves the actual render pipeline and packet configuration;
CMake writes `gcnllr-services/renderer-recipe-abi.json` and checks the selected
versions and sizes against the compiled types. Build receipts snapshot that
configured contract and reject metadata changes during compilation. The default
retail/packet contract is unchanged; other supported renderer configurations
retain their own versions and sizes. Tools use the pinned core's contract by
default; `--runtime-abi FILE` selects a renderer-produced contract explicitly.
Compilation rejects a differing manifest contract or row layout. Title builds
record the actual built contract, and packaging validates against that receipt,
including legacy database seeds. A layout or shader-semantics change requires
a renderer version bump and a fresh export; incompatible rows cannot ship inert.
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
declarations remain supported; a title declares one format at a time.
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
are restored too. Shader modules and layouts are shared across raster states.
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
to conceal compilation. Fallback coverage must be qualified against the current
renderer; the existence of a manifest does not establish total coverage.
The retail general path supports lighting without normal attributes, normalized
texgen and post matrices, all eight UVs, indexed and expanded line/point draws,
overlays, supported logic mappings, polygon offsets, destination alpha where
the device supports dual-source blending, and late Z-textures. Strict early-Z
with active alpha testing still requires the exact shader: the current depth
attachment has no passed-sample mask for an exact two-pass implementation.
Other counted residuals include unsupported logic operations, line partner
data colliding with real UV5/6, little-endian indexed arrays, malformed or
unresolved input, and allocation/staging limits. Refusals retain the draw and
its exact shader; they are never hidden by pacing changes.

Compile requests promote blocking work into an urgent lane. During preparation
the worker count is derived from available hardware threads; during gameplay
background workers use lower Windows priority, with a portable no-op on other
systems. Cache maintenance runs after draw waiters are woken. Driver blobs have
a bounded decoded-memory cache and a bounded batched writer; driver/device keys
remain Dawn's own and are separate from portable recipe state.

Every build retains a bounded hitch-event and per-field cost ring without an
environment variable. Normal session exit writes `hitches.json` and
`frame-costs.json`. Pipeline waits include exact fallback reasons; worker
records include queue and compile time. `tools/hitch_report.py SESSION --output
REPORT.json` joins those events to `frame-times.csv`, explicitly naming any
unattributed interval over 25 ms. Loading ranges can be supplied explicitly;
the report does not guess that an unexplained interval was loading.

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
