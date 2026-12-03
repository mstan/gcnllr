# SPDX-License-Identifier: MIT
"""Copy one committed graphics cache without changing the original database."""
from contextlib import closing
from pathlib import Path
import sqlite3,sys
from tempfile import TemporaryDirectory

def seed_graphics_device_cache(directory: Path, source: Path) -> None:
    """Snapshot an existing Dawn cache into a new cache directory."""
    target = directory / 'dawn_cache.db'
    if target.exists() or not source.is_file():
        return
    try:
        # Copy committed rows, including rows still held in the source WAL.
        # The caller holds the destination profile lock.
        with TemporaryDirectory(dir=directory, prefix='device-cache-') as temporary:
            pending = Path(temporary) / target.name
            with closing(sqlite3.connect(source.resolve().as_uri() + '?mode=ro', uri=True)) as previous, \
                 closing(sqlite3.connect(pending)) as current:
                previous.backup(current)
            pending.replace(target)
    except (OSError, sqlite3.Error) as error:
        print(f'Could not reuse the graphics device cache: {error}', file=sys.stderr)
