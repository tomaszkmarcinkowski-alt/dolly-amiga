# FFS module merge A/B — WinUAE AmigaOS 3.2

Comparison against f18c828 (standalone ffs_vet.plugin for audit/Undelete
and ffs.plugin for Smart Copy). Prototype exposes the separate audit
entry in a DOLO extension in ffs.plugin without changing the model for
SFS/PFS. The main branch and QA candidate are unchanged; do not promote
this prototype to production.

Sampled Fast RAM drop with plentiful memory, at matching read/progress
boundaries. This is operation working RAM including loaded segments,
not OS totals or GUI memory. No Chip RAM drop in these runs.

| Path | Split (bytes) | Merged (bytes) |
|------|---------------|----------------|
| Disk Vet DOS/7 | 22,840 | 53,480 |
| Undelete DOS/7, 2,097,664 bytes to hash sink | 79,760 | 85,896 |
| Smart Copy DOS/7, plan and ranges only | 54,024 | 73,480 |

With 64 KiB free Fast + 96 KiB free Chip both completed, but the
merged runs dipped by 73,464 bytes of Chip RAM on all three paths.
With 64 KiB free Fast + 48 KiB free Chip the split passed all three;
the merged variant did not load for Disk Vet or Smart Copy, and
Undelete returned no validated candidates. Undelete/Smart Copy were
run after a fresh boot for the second half of the 64+48 check.
Native tests ran through test programs, not the Dolly GUI.

Matched output: Vet audit report hash 439e7abb, full 4,608-block
DOS/7 volume; Undelete FNV1a 7a06f7c5 with one validated candidate;
Smart Copy 5 blocks, 2 ranges, hash ff0def15. HDF SHA-256 unchanged:
59d84dfe20ab5c8f219bdd575804ab58712f3785894c4da97940f75aac4f995e.
MC68000 builds, 54/54 host tests and combined candidate native audit
fixtures passed. No physical-machine or OS 2.x claims.

Separate FFS files total 81,532 bytes vs. merged 77,508 bytes.
Matched release-shaped ZIP: 607,154 → 604,280 bytes (−2,874; 0.47%).
Remaining six modules, including SFS and PFS, are unchanged.
Recommendation: keep ffs.plugin + ffs_vet.plugin. No merge or push.
