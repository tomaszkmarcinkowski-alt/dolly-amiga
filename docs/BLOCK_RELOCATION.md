# Shared block relocation planner (DOL-086)

`dolly_relocation_plan()` is a filesystem-independent, read/write-free
planning primitive; it is not wired into Clone and resize or Defragment yet.
It adds no plugin ABI change.

1. FFS/PFS/SFS adapters must independently verify a full allocation/ownership
   census and predict post-resize metadata positions. If the result is
   ambiguous (wrong checksums, orphaned allocations, duplicate owners,
   geometry mismatch), stop. Determine each format's legal extent splits,
   logical block unit and preferred destination arena. Supply sorted occupied
   runs, including reserved blocks, and sorted legal destination holes.
2. The planner copies fixed runs in place. It moves only the out-of-bounds
   portion of a splittable run, or a full run if contiguity is required.
   Explicit MOVE requests also work within the existing volume bounds.
   Target holes exclude all occupied source positions and future metadata.
   There is no capacity-sized bitmap. Adjacent holes coalesce; workspace
   scales with supplied holes, and the result scales with move records.
   Unsplittable runs get best-fit placements before splittable runs.
   The planner does not prove a global minimum geometry or optimal packing.
3. An adapter preflights all rewritten references, extent limits, new
   allocation maps and journal capacity **before** destination mutation.
   Every move retains its opaque owner and the exact source-to-destination
   translation. Clone onto a separate destination can read all payloads from
   an immutable source; the same map also permits copy/read-back before
   switching references in a future offline in-place operation.
4. Any writer must separately enforce source/target identity and bounds,
   revalidate the census before writing, handle interruption, and audit the
   completed clone. For defragmentation, adapters must choose source
   fragments and a legal contiguous destination arena, obtain exclusivity,
   and implement a recoverable metadata switch. This primitive does not
   support overlap/cycles or make a sequence of plans crash-atomic.

Host tests cover tail-only shrink, whole-run moves, split reservations,
adjacent holes, 64-bit bounds, rejection without a published plan, and
4,000 deterministic cases with byte-payload verification after copying.

## Data projection

`dolly_relocation_view_open()` consumes a successful plan and wraps an
unchanged source as another read-only `DollyBlockSource`. Streaming the
projection to a distinct target reads nominated bytes from their original
positions and the rest at the same offsets. New space past the source end
reads as zero except where a move was planned. Released blocks still within
the view retain old bytes, as in an unmodified raw clone; this projection is
not a scrubber or substitute for applying the new allocation map.

The view independently bounds addresses and rejects overlapping targets,
copies the move map, and propagates partial reads/errors without issuing
writes. The adapter can compose its verified metadata overlay on top and use
the existing transfer APIs only after checking physical target identity.
