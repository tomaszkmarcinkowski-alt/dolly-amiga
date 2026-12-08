#include "dolly_inventory_diagnostic_fixture.h"

int main(void) {
    inventory_diagnostic_suite(dolly_inventory_diagnostic_header,dolly_inventory_diagnostic_row,
                               dolly_inventory_diagnostic_details);
    puts("Inventory header, declared RDB and MBR fields: OK.");
    return 0;
}
