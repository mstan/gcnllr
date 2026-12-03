# SPDX-License-Identifier: MIT
"""GameCube engine entry: native title products, or an explicitly selected LLE floor."""
import sys

if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='build-lle':
        del sys.argv[1]
        from reference_build import main
    else:
        from title import main
    raise SystemExit(main())
