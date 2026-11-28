// SPDX-License-Identifier: GPL-2.0-or-later
// iPad addition: builds a small FAT16 disk image (MBR + one partition) from a folder, so files the
// user puts in the Drivers folder show up in Windows as a drive, with no network needed.
#ifndef WINIOS_FATIMG_H
#define WINIOS_FATIMG_H

#include <stdint.h>

/* Writes a disk image holding every file and folder under src_dir (names starting with "." are
 * skipped). Returns 0 on success. On failure returns -1 and puts a short reason in err.
 * The volume label is WINDRIVERS. Total content is limited to about 1.9 GB. */
int winios_fatimg_build(const char *src_dir, const char *out_path, char *err, unsigned errlen,
                        uint64_t *out_files);

#endif
