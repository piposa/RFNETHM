// SPDX-License-Identifier: GPL-2.0-or-later
#include "diag_journal.h"
#include <string.h>
void rf_diag_journal_boot(rf_diag_disk_t *d, bool valid, uint32_t reset)
{
    if (!valid || d->magic != RF_DIAG_MAGIC || d->version != 1) memset(d, 0, sizeof(*d));
    for (unsigned i = RF_DIAG_HISTORY - 1; i > 0; i--) d->history[i] = d->history[i - 1];
    d->history[0] = d->current;
    uint32_t boot = d->current.boot + 1;
    if (!boot) boot = 1;
    d->magic = RF_DIAG_MAGIC; d->version = 1;
    d->current = (rf_diag_record_t){.boot = boot, .reset = reset};
}
