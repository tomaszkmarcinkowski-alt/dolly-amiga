# DOL-090 integrated GUI checks

Portable assertions classify an exact fit, width-only, height-only,
both-axis and nonpositive available space. This is pixel arithmetic,
not evidence of an Intuition window actually opening. The native
build must additionally compile the real GadTools entry points and
all translated diagnostic strings, including both Polish catalogs.

Use one visible WinUAE instance, disposable HDF copies and the standard
640×256 Topaz/8 profile first. Keep the 1:1 control profile unchanged.

| Entry point | Native behavior to verify |
| --- | --- |
| Dolly startup | Built-in English and localized launch; no clipped action controls. Oversized selected font retries with Topaz/8; stored setting stays unchanged. |
| Source and Destination | Physical / Partition / Logical / File; Object Information retains three readable lines in physical and partition views at standard dimensions. Query, Use and Cancel remain reachable. |
| Settings | I/O, Behavior and GUI pages; translated widest button enabled and readable after retry, without writing new preferences. |
| Information | Ordinary inventory and HFS with system folders; both lists, Copy and Bless remain reachable. Use only a disposable copy if testing a write. |
| Disk Vet | Main log plus file-selection view when available; summary and control strip fit. With oversized font, open in Topaz/8 or report the actual missing dimension. |
| Surface Scan options | Start/Cancel and all numeric-field controls fit. Cancel has no media side effects. |
| Sheep Counter / scan Log | Open after a disposable read-only scan starts or completes; Dismiss, Previous/Next and Save controls reachable as appropriate. |
| Short requester / Warning Review | Long translations and larger font; Cancel remains available before timed acceptance; no destructive write when dismissed. Warning Review also needs DOL-089 divider tests. |

Also test a screen with only the horizontal dimension too small, only
the vertical dimension too small and both too small. Verify the terminal
message identifies the named window and gives both measured rectangles
without requiring the failed window to exist. Use the same screens with
a large interface font and the application locale unchanged. Do not mark
the item complete solely on the basis of the native cross-build.

## Observed on WinUAE

The stock `cac3136` Dolly launched at 640×256 in AmigaOS 3.2.
With a separate test preference selecting Courier/24, Dolly reported
“The selected font does not fit this screen. Dolly will use Topaz 8.”
It opened the main window with Topaz/8 and left the SHA-256 of the
test preference file unchanged. Standard Topaz/8 Clone and Resize
opened its three-row Warning Review and Cancel preserved both complete
disposable hardfiles. Separate native tests of the direct
width/height failure requester and longer translated layouts remain
unrecorded; the pixel classifier is covered on the host.

A QA-only executable linked the actual geometry and diagnostic code
at `cc4b322` (`8d42f39` production fix) and opened disposable custom
screens in one visible WinUAE instance, with no disk attached. The
observed diagnostics were:

| Failure | Required | Available |
| --- | --- | --- |
| Width only | 554 × 165 | 548 × 245 |
| Height only | 554 × 165 | 628 × 89 |
| Both dimensions | 554 × 165 | 548 × 89 |

Each visible requester reported the failed Topaz/8 retry. The ordinary
640×256 Topaz/8 app launch worked on the same profile. This complements
the separate stock Courier/24 fallback test above; it did not test a
German or Polish native desktop or AmigaOS 2.x.
