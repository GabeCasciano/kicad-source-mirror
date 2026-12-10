# CDT 2.1.0 (vendored for kicad-custom)

Constrained Delaunay triangulation with Ruppert refinement, by Artem Amirkhanov and contributors.

- Source: https://github.com/artem-ogre/CDT
- Release tag `2.1.0`, commit `d66c2024ea3d7f06dca22bcbea93a8d5211ef5fb`
- Archive: https://github.com/artem-ogre/CDT/archive/refs/tags/2.1.0.tar.gz
  (sha256 `4b17289c589fbaf3a961f250809f55a9e6ceccc627fbc36ded3a151c81fa7d43`)
- Copied: `CDT/include/*` into `include/`, and `CDT/LICENSE`, `CDT/LICENSE-LLVM.txt`,
  `CDT/LICENSE-predicates.txt`. **Unmodified, header-only**: `CDT_USE_AS_COMPILED_LIBRARY` is never
  defined, so `#include "CDT.h"` pulls in the implementation.

Licences:

- CDT itself: Mozilla Public License 2.0 (`LICENSE`).
- `include/predicates.h` (William C. Lenthe's robust geometric predicates): BSD-3-Clause
  (`LICENSE-predicates.txt`).
- `include/portable_nth_element.hpp` (from LLVM libc++): Apache-2.0 WITH LLVM-exception
  (`LICENSE-LLVM.txt`).

Only `pcbnew/pdn/pdn_mesher.cpp` (and its QA test) include it.
