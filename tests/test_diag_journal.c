// SPDX-License-Identifier: GPL-2.0-or-later
#include "diag_journal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    rf_diag_disk_t disk; memset(&disk, 0xff, sizeof(disk));
    rf_diag_journal_boot(&disk, false, 1);
    assert(disk.current.boot == 1 && disk.current.reset == 1 && disk.history[0].boot == 0);
    disk.current.phase = 3; disk.current.error = 1; disk.current.detail = 0x107; disk.current.uptime_s = 42;
    // Re-create state from stored bytes, with no RTC or other retained RAM.
    unsigned char flash[sizeof(disk)]; memcpy(flash, &disk, sizeof(disk)); memset(&disk, 0, sizeof(disk));
    memcpy(&disk, flash, sizeof(disk)); rf_diag_journal_boot(&disk, true, 1);
    assert(disk.current.boot == 2 && disk.current.error == 0);
    assert(disk.history[0].phase == 3 && disk.history[0].error == 1 && disk.history[0].detail == 0x107);
    assert(disk.history[0].uptime_s == 42);
    for (unsigned i = 0; i < 8; i++) rf_diag_journal_boot(&disk, true, 6);
    assert(disk.current.boot == 10 && disk.history[0].boot == 9 && disk.history[3].boot == 6);
    disk.version = 999; rf_diag_journal_boot(&disk, true, 1);
    assert(disk.current.boot == 1 && disk.history[0].boot == 0);
    puts("PASS: cold-power restoration, last phase/error preservation, bounded history and invalid-record recovery");
}
