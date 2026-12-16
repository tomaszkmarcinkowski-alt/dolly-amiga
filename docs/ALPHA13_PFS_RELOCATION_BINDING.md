# PFS relocation review and replay binding (host rehearsal)

The optional Linux host test uses existing regular files opened only
read-only and pinned by descriptor. It rejects symlink endpoints,
same-device/inode aliases, wrong target sizes, out-of-bounds partitions,
and concurrent cooperative exclusive locks. The review captures source
and target identity, extent, and modification/change stamps. Streaming
SHA-256 binds the selected source bytes, exact target-before bytes, and
projected target-after bytes. Restage reopens both endpoints, rebuilds
the metadata projection, and accepts only when all three digests and
identities agree. The returned read-only view keeps both descriptors
open and checks their stamps around reads. It takes no write action.

Regression covers hard links, symlinks, byte-identical target
replacement, tampered projection fingerprint, in-flight target
modification, and source payload modification after review. The
metadata-only test preview remains separate and avoids reading payload.

Advisory flock and stat checks are not authority to write or a defense
against concurrent hostile users. A production workflow must hold
exclusive verified source/target isolation and pin the same medium
through staged transfer, complete readback, and final commit. For a
new file, the corresponding handshake must bind its exclusive
temporary output and ensure the final path is not a source alias or
silently overwritten at commit. For an Amiga physical target, use
verified device identity and media epoch, not host inode semantics.
No GUI, default tool behavior, transfer writer, or physical target is
enabled by this rehearsal.
