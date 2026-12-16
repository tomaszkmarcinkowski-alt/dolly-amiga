# Warning Review divider (DOL-089)

Drag the three dots between the warning list and details. The six-pixel
hit area has no border.
The full gap is draggable without covering the list scrollbar. It starts at
25% list and 75% details, constrained by the minimum width of the current
font and controls. Only a guide line moves during the drag. Release to apply; resizing
the whole window preserves the ratio where the minimum sizes permit it.
The divider and details box match the rendered ListView's height, including
when GadTools rounds the list down to a whole number of font rows.

Selection, warning order, approvals and countdown state are unchanged.
The details view anchors the first visible text after reflow; on GadTools
V39+ the list retains its first visible entry. Older GadTools does not
expose that position through its public API. The list still retains the
selection and scrolls to it on these systems.

Native regression checklist (use disposable images):
- With 640×256 Topaz/8, open a multi-row Warning Review and move the divider
  both ways. Verify both limits, no redraw of gadgets during motion, and
  working selection, both scrollbars and Cancel after release.
- Scroll the warning list without changing the selection and go to a later
  page of details. Move the divider and resize the window; verify the visible
  row and text anchor on GadTools V39+.
- Hold the divider through the 10-second countdown, release it and verify
  that authority/buttons did not change except due to elapsed time. Esc and
  Close must still cancel. Verify no file changes on Cancel.
- Repeat with long translated labels, and ensure the interface still opens
  and cancels using OS2.04 without a V39 library call.

## Observed on WinUAE

In one visible AmigaOS 3.2 instance at 640×256 with Topaz/8, the
`cac3136` production Warning Review implementation was exercised by
a data-only fixture with 32 rows. Dragging changed the left panel from
261 to 187 pixels without changing the 548×179 window. The selected
entry and the first visible list row stayed put, while the details
rewrapped at the same text anchor. A click without movement did not
change the split. During a separate one-row 10-second warning, holding
and moving the divider did not approve the warning; Proceed enabled
only after time elapsed, and Cancel returned without approval.

The stock `cac3136` executable showed the same divider in actual
Clone and Resize on a disposable DOS/7 source with 2048-byte blocks.
It presented the relocation warnings, allowed a divider drag and
returned “Transfer cancelled.” Complete before/after hashes of both
hardfiles matched. This run establishes cancellation, not write
qualification. AmigaOS 2.04 and physical hardware were not tested.

Final interface check: the stock `6543d29` executable opened the actual
DOS/7 2048-byte-block Clone and Resize Warning Review at 640×256 Topaz/8.
Only three two-pixel-high dots were painted in the entire six-pixel gutter.
Dragging from the leftmost hit pixel changed the ListView width from
261 to 187 pixels; its 124-pixel height and the 548×179 window held steady.
Cancel left the complete source and target hardfiles byte-identical.

## Details scrollbar and captions

The right panel paints the same styled text as the paged review, with a
native 16-pixel GadTools scrollbar outside the text frame, flush to its
right edge at the full height of the warning list. The scrollbar
replaces **More**. It scrolls by text line and is disabled when the whole
message fits. Approval, alternate action and option cycle are on the
left of the footer, with **Cancel**/**Close** on the right in the same
row. An optional checkbox or file picker can occupy another fixed
line above the actions. The footer has the same five-pixel inset from
the inner window edge as the top of the panels. Captions start at the
normal GadTools inset without status markers or extra spaces; the full
title appears in the right pane if shortened in the list. The scrollbar
never sends an approval event, and mouse
movement on its thumb redraws the text body without repainting controls.
Dragging the divider still reflows the text and seeks the previous first
visible text before clamping to the last available line range.

In the 640×256 Topaz/8 browse QA case (548×179 review with a 124-pixel
aligned list), the right scrollbar is 16 pixels wide, the body holds
seven styled lines with an action footer, six with an additional
checkbox row, or eight in an information-only review. These are geometry
estimates from the measured 124-pixel baseline. At that resolution, a
test-only WinUAE fixture verified arrow/rail/thumb, a disabled range on
short text, retained scroll position after divider movement, fixed
controls, timed approval and Cancel. The flush-rail fixture aligned
both ListView rails at 124 pixels high; dragging the divider changed
the list width from 261 to 194 pixels without moving the rail or
Close. Pending, confirmed and kept captions had the same five-pixel
native inset. With the final default, a fresh 548×179 review measured
130 px on the left and 392 px on the right, excluding the gap. A drag
and resize to 574×211 kept the selected proportion. A dependent
warning opened in the same window with a separate checkbox row;
the main actions stayed aligned with Cancel. Both compact and
resized views retained the five-pixel window insets. The combined
release preflight includes real operations
on disposable images; see [Alpha 13 qualification](RELEASE_ALPHA13.md).

## Smallest useful size

The two panes now reserve space for a readable truncated caption and a
32-digit-wide details column (measured in the actual dialog font).
Optional footer rows count against the window's minimum but only consume
space when the selected row uses them. The right pane does not repeat a
truncated caption when the message already begins with that caption.

With 640×256 Topaz/8 under AmigaOS 3.2 in WinUAE, the actual Clone and
Resize Review stopped at 428×140 instead of 342×114. At that size the
two rails are both 84 pixels high and the two action buttons are aligned.
This was a layout test; the clone was not approved.

Interactive resize detaches the old GadTools controls at SIZEVERIFY and
refreshes the window frame before attaching the new layout. This keeps
old rail graphics off the bottom border. Two shrinks to 428×140 in
WinUAE 3.2 at 640×256 Topaz/8 left a clean border.
