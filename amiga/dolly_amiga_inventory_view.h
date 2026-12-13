#ifndef DOLLY_AMIGA_INVENTORY_VIEW_H
#define DOLLY_AMIGA_INVENTORY_VIEW_H
/* M1.45: dedicated, explicitly requested, read-only AmigaOS inventory.
 * Snapshot reads are separate from the explicit Restore RDB action.
 * A device with unsupported geometry is
 * displayed as unverified, not silently treated as empty.
 */
#include "dolly_endpoint.h"
#include "dolly_mac_system.h"
#include "dolly_inventory_engine.h"
#include "dolly_amiga_partition_scan.h"
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <exec/lists.h>
#include <utility/hooks.h>
#define DOLLY_INVENTORY_ROWS (DOLLY_PART_MAX + 1u)
typedef struct DollyNativeInventoryView {
    struct Window *window;
    APTR visual;
    BPTR module;
    uint32_t module_entry;
    struct Gadget *gadgets;
    struct Menu *menu;
    struct List rows;
    struct Node nodes[DOLLY_INVENTORY_ROWS];
    char row_text[DOLLY_INVENTORY_ROWS][88];
    struct List header_rows;
    char ata_identify[88];
    struct Node header_nodes[DOLLY_INVENTORY_HEADER_ROWS];
    char header_text[DOLLY_INVENTORY_HEADER_ROWS][DOLLY_INVENTORY_HEADER_BYTES];
    const char *clipboard_row;
    struct List details;
    struct Node detail_nodes[DOLLY_INVENTORY_DETAILS];
    char detail_text[DOLLY_INVENTORY_DETAILS][DOLLY_INVENTORY_DETAIL_BYTES];
    unsigned detail_count,selected_detail;
    DollyNativePartitionMap map;
    DollyMediaGeometry geometry;
    char driver[64];
    ULONG unit;
    char device_info[112];
    char status[112];
    unsigned count;
    unsigned selected_partition;
    unsigned char verified,hfs_file;
    DollyEndpoint hfs_endpoint;
    uint64_t hfs_media_bytes;
    DollyAppleVolume hfs_volume;
    unsigned char hfs_volume_header[512];
    char hfs_metadata[4][88];
    DollyMacSystemFolders *hfs_folders;
    char (*hfs_labels)[DOLLY_MAC_SYSTEM_PATH_CAP+40];
    struct List hfs_rows,hfs_header;
    struct Node hfs_nodes[DOLLY_MAC_SYSTEM_FOLDER_LIMIT],hfs_header_nodes[4];
    struct Gadget *hfs_listview,*hfs_header_view,*hfs_bless;
    struct Hook hfs_row_render;
    unsigned hfs_selected;
    ULONG hfs_top_item,hfs_header_top;
} DollyNativeInventoryView;
int dolly_inventory_view_open(DollyNativeInventoryView *view,
                               struct Window *parent,struct Screen *screen,
                               const DollyEndpoint *source);
void dolly_inventory_view_pump(DollyNativeInventoryView *view);
void dolly_inventory_view_close(DollyNativeInventoryView *view);
void dolly_inventory_view_refresh_font(DollyNativeInventoryView *v);
#endif
