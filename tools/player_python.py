# SPDX-License-Identifier: MIT
"""Enter engine tools under the isolated application-local interpreter."""
from pathlib import Path
import runpy,sys

if __name__=='__main__':
    tools=Path(__file__).resolve().parent
    sys.path.insert(0,str(tools))
    sys.argv=sys.argv[1:]
    if not sys.argv or Path(sys.argv[0]).resolve().parent!=tools:
        raise SystemExit('The application is incomplete. Extract a fresh copy before playing.')
    runpy.run_path(sys.argv[0],run_name='__main__')
