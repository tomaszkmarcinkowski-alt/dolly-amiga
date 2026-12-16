# Dolly Alpha 10 candidate regression (243d394)

This is a private QA candidate, not an Alpha 10 publication. The executable
still identifies itself as Alpha 9 in the GUI. A public build must display the
correct version and receive a separate package smoke test.

- MC68000 executable SHA-256:
  `a9f1bae80d0536ca39e14f4deb7518348f0e8cf484f3e1583083b2caaf7b8503`.
- FFS plugin SHA-256:
  `b0683377adf2a768f3aa86772da7c1a6528348e09d7be21e574e25673c1c510d`.
- Native GUI and all five grouped plugins built; host CTest 76/76.
- WinUAE / AmigaOS 3.1 (dos.library 40.3) and 3.2 (47.30), same executable
  and FFS plugin, disposable 516,096-byte RDB images, selected DOS/1 PART
  LBAs 512–639, standard emulated IDE. No physical Amiga or AmigaOS 2.x test.

| DOS/1 GUI case | 3.1 | 3.2 | Changed LBAs from that case's input |
|---|---|---|---|
| Fresh selected in-place write | Pass | Pass | 576, 577, 579 |
| Check restore file, cold resume from saved fixture IFF | Pass | Pass | 512, 576, 577 |
| Start over after ABRT only | Pass | Pass | 512, 576, 577, 579 |
| Start over after partial metadata writes | Pass | Pass | 512, 576, 577 |
| Finish after full reconstruction while still marked ABRT | Pass | Pass | 512, only four bytes |

All ten resulting images matched the same expected full-image SHA-256
`7cfde31e741b3f5f4a3d54f60d93331b2bb73acb808362909183f688ad04f60e`.
Recovered payload `DIR/AN` matched exactly. IFF resume and terminal ABRT
cases included an additional read-only cold boot and file readback on both
systems. The full image comparisons confirmed no change outside the selected
partition. The IFF fixture was kept alongside a separately mounted approved
copy; no new HDF is offered by Start over.

**Validate OFS/FFS: four read-only cases, two on each OS.** The clean ADF had
no findings; the invalid bitmap flag was reported on the second ADF without
skipping checks of reachable directory and file references. Saved logs
confirmed both outcomes, and both input hashes remained unchanged.

**Fresh Stop → export → cold Resume, supplemental:** On both OS versions
a separate instrumented executable from the same commit
(SHA-256 `869d4059397db33187b3d0bdbf83dfc4bd2a8104e689b7530da2dd6dcb72ce4f`)
provided a deterministic pause after the third verified write. The Stop
gadget and Save restore file requester produced two independent 4,524-byte
IFFs. Both stopped images matched the expected ABRT state byte-for-byte.
The ordinary candidate executable, not the instrumented build, resumed
each fresh IFF after a restart; the result again matched the expected full
image and cold payload. The separate fingerprint export was not part of this
run; a separately kept IFF copy was used as approval.

The private ZIP contains the ordinary candidate executable, all five
plugins, icon, license, checksums and draft release notes. The four
non-FFS plugins were cross-built; the WinUAE checks here exercised FFS only.
