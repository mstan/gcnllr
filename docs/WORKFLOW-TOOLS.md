# Preparation tools

`tools/workflow_support.py` provides correlated GameCube debug requests,
receipt and runtime-library verification, isolated sessions with preserved
memory cards, validated original ISO/GCM boot regions, and exact donor-lock
dependency preparation. Title profiles, REL/PAK readers, graphics caches,
controller routes and product payloads remain with their consumers.

Consumers can pin a separate `gcnllr-tools` submodule to use these helpers
without changing their runtime pin. Pass the runtime checkout to
`prepare_dependency(engine, work, dependency_id)`; the helper resolves that
checkout's pinned donor lock and reuses only an exact clean dependency. Set
`acquire=False` to require an existing offline checkout. Original disc images
are opened for reading only. Existing different extracted data is rejected.
Compressed-image conversion remains with the existing donor image pipeline.

`tools/debug_transport.py` is an MIT-licensed newline transport. Its
`JsonLineClient` takes caller-owned `encode` and `validate` functions and an
explicit `max_response`; command encoding, response IDs and size policy stay
with the protocol adapter. A failed read closes the connection without
retrying a potentially mutating command or terminating the runtime.

`tools/artifact_closure.py` retains wiillr's PE import/export and forwarder
checks, ELF dependency relocation and Mach-O dependency/signing checks.
This module is GPL-3.0-or-later; its license is
`licenses/wiillr-tools-COPYING`. It is independent of the MIT transport and
receipt/session helpers. Consumers distributing that module must retain its
license and corresponding source obligations.

The synthetic contracts in `tests/test_workflow_support.py` and
`tests/test_shared_transport_artifacts.py` require no game data. They verify
fragmented and malformed replies, pending-request timeout behavior, artifact
mutation and dependency closure, disc bounds, card preservation and pinned
dependency acquisition/reuse.
