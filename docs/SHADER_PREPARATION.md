# Automatic graphics preparation

Normal Play prepares known pipelines before the machine starts, retains the
player's learned recipes and device cache, and uses a prepared general shader
while an unseen supported retail shader compiles. This is shared renderer
behavior. There is no player strategy setting or shader mod to enable.

Title repositories supply data through `application.pipeline_manifest`:

```json
"pipeline_manifest": "shaders/pipelines.json"
```

The manifest identifies the original disc ID, revision and SHA256. Its portable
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

Packaging performs this conversion automatically and places the resulting
`initial_pipeline_cache.db` beside the native runtime. Source Play derives its
seed automatically in the writable profile. Legacy `application.pipeline_cache`
declarations remain supported; a title declares one format at a time.

The renderer owns recipe compatibility. It separates stores by the version and
size of every compiled recipe type, including types absent from a seed. A new
store inherits compatible committed rows from previous stores using SQLite,
including retained WAL data. The launcher holds the profile lock. Manifest
updates keep learning in the same compatible store; older ABI stores remain
available for downgrades. Device blobs remain separate under Dawn's cache keys.
Changes to a recipe's layout or generated shader semantics must bump its version.

Known configurations and their general-shader fixed-function states finish
preparation before initialization returns. A runtime with no manifest still
prepares the general shader's initial state. A new fixed-function state may need
preparation at first use, so a manifest alone is not an exhaustive guarantee.

The retail fallback borrows the existing native GXCore vertex/material planner
and general shader. The retail owner still supplies its live GPU textures,
mapped projection/raster, and exact batch indices. Specialized compilation is
asynchronous only when that caller can supply a correct fallback. Unsupported
depth, Z-texture, line/point, normalization, high-UV or cached-normal forms retain
their exact blocking pipeline. No draw is discarded to conceal compilation.

Static discovery should use a known material/setup format. It must not become
an exhaustive disc scan. Material systems can construct their TEV expressions
from runtime shadow, toon, texture and render-mode state; their stored material
descriptors do not enumerate all reachable pipeline configurations. Capture those
states with the normal developer input/scene tools and retain the general path
for configurations outside the catalog.

For qualification, force the general path in an optimized development candidate
using `GCNLLR_VALIDATE_GENERAL_SHADER` before preparing the warm catalog. This
diagnostic is compiled out of player builds. `GCNLLR_GX_PROFILE` retains the
existing blocking-wait records and adds one unique-encounter summary at exit.
Its denominator is distinct retail keys actually encountered, not repeated warm
draws. Report startup cost separately, retain a held-out character/effect, and
keep native game fields distinct from interpolated host presents. Development
ring or deliberate pause intervals are not production throughput measurements.
