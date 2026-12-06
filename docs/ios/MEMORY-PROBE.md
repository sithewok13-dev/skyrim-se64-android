# iOS memory probe: findings (Dec 2026)

Device: iPhone 18 Pro Max (iPhone19,3), iOS 27.2.1, 11.2 GB RAM, 16 KB pages.
App: `ios/memprobe` (no game code or data), signed by ios-pipeline's
"Sign with app profile" with an explicit App ID and Ad Hoc profile carrying
Extended Virtual Address Space and Increased Memory Limit. Feather drops
those entitlements when re-signing; sign with the pipeline instead.

## What iOS gives the app

| | Without the entitlements | With them |
|---|---|---|
| Memory before iOS closes the app | 3.3 GB | 6.0 GB |
| Free address space above 4 GB | ~4 GB at 0x7000000000 | 64 GB at 0x7000000000 (to ~0x7f00000000) |

Held by iOS in both cases: the system libraries (0x180000000-0x2ec000000,
slid each boot), 0x2fa000000-0xfc0000000 and 0x1000000000-0x7000000000.
Below 0x100000000 is __PAGEZERO.

## The Android layouts on iOS

- Skyrim's own image at 0x140000000 is free.
- Everything else in the "fast" layout is blocked, and the low half of the
  "legacy" layout (stack, TEB, CRT, TLS, heap, guest VM, thread slots, map
  windows) is too. d3dx9_42 at 0x180000000 is inside the system libraries.
- Several ranges share 4 KB pages that must differ (mapped vs faulting);
  iOS pages are 16 KB.

## Draft iPhone layout (`ios/memprobe/ios_layout.h`)

The image stays at 0x140000000; every other range moves into
0x7000000000-0x7e01000000, each on its own 16 KB pages. On the phone all 34
ranges were free alone and held all at once (probe v2).

Work this implies (not done): the runtime's constants for these ranges
(a few dozen places in `engine/`, mostly the TEB at 0x400000000), rebasing
the two redist DLLs (d3dx9_42, x3daudio1_7), and the dispatch-page offsets
moved by 0x3000/0x6000 to keep 16 KB pages apart.

Still unknown: the converter's output built for iOS (Mach-O, no JIT), the
graphics (DXVK on MoltenVK), real memory use in play against the 6 GB.
