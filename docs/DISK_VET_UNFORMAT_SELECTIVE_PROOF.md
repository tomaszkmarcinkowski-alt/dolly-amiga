# Selective DOS/1 Unformat: offline write-plan proof only

This host-tested prototype is **not wired to any writer or GUI**. The
existing exact pre-format reference restore and selective new-HDF paths
remain unchanged. Do not pass these patches to the existing DVM3 journal
or execute them on a device.

`dolly_unformat_ffs_selective_plan` accepts a guarded current DOS/1
volume and an independently trusted, stable pre-format volume (flat or
partition extent). The caller supplies 1–16 distinct volume-relative
file header keys paired with their exact 512 trusted bytes. There may be
at most 32 retained entries including required ancestor directories.
Sector size is 512 bytes and candidate bitmap pages must be inline.
The existing reference planner verifies both geometries and proves the
current volume is empty, with all bytes outside the quick-format root
and bitmap pages equal to the old volume. Independent audits reject
unknown current/reference allocations, ambiguous ownership, and
incomplete traversal. Unverified or overwritten files must instead
follow the separate file recovery path, not this proof.

The builder proves selected entries are reachable in the old hash
chains, validates DOS/1 hash buckets, and prunes file and directory
sibling chains while retaining their actual paths. Root metadata comes
from the current quick-format state, with only the hash table and
checksum replaced. Other altered directory/header sectors change only
the affected hash links, directory hash table and checksum. The
existing ownership planner derives a bitmap for the retained graph
without freeing an allocation from the current source. A same-geometry
memory overlay checks all modified sectors against their exact preimage
and is audited again, including allocation reconciliation. Unselected
stale bytes, block extensions, file payloads, and other partitions are
never written or changed by the plan. The checked result contains
ordered metadata and bitmap patches with the root last.

A write implementation needs a **different persistent journal kind**
with exact source/partition identity, authenticated user-supplied
reference binding, and deterministic rederivation of the selection
and proposal against a normalized preimage. It must handle interruption
and reject torn, absent or foreign sectors; it must re-audit the
written view before reporting success. The currently documented DVM3
exact-reference transaction cannot provide those semantics by being
fed arbitrary metadata patches. The prototype exports only a proposal
and exact plan comparison, never a writer, undo operation or release
capability.

## Developer results

- Synthetic two-file/nested fixture: retained one member of a collision
  chain, allocated its directory/header/data only, preserved current
  volume label and all nonpatch bytes, and exact in-memory inverse.
- Host negatives: no selection, duplicate/mismatched/detached selected
  header, cancellation, pre-existing unknown claim, nonempty volume,
  and a byte change in either selected or unselected payload.
- AmigaOS-formatted QA fixture (host read-only test): independently
  staged `Sub/Large.bin` (header 867) and `Small.txt` (header 1036) from
  the first partition of a two-partition RDB HDF against a trusted flat
  1,760-sector reference. Both plans consisted of root and bitmap only;
  both source files retained their exact SHA-256. No WinUAE write or
  cold-undo test was run.
- MC68000 planner object cross-compiles with strict warnings.
