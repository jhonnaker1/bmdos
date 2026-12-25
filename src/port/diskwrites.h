/*
 * diskwrites.h - disk images' writes, gathered, and reads, fetched ahead
 * (diskwrites.c). Called by
 * DOSBox Pure (src/patches/dosbox_pure_disk_writes_patch.diff) and
 * platform.c.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMDOS_DISKWRITES_H
#define BMDOS_DISKWRITES_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

struct bmdos_disk;

/* An image open for reading and writing as F. Until bmdos_disk_close(),
   which leaves F open, nothing else may use F without
   bmdos_disk_flush_file() first. NULL if there is no memory. */
struct bmdos_disk *bmdos_disk_open(FILE *f);
void bmdos_disk_close(struct bmdos_disk *d);

/* SIZE bytes at OFFSET. Return how many were read or written. */
size_t bmdos_disk_read(struct bmdos_disk *d, int64_t offset, void *data, size_t size);
size_t bmdos_disk_write(struct bmdos_disk *d, int64_t offset, const void *data, size_t size);
/* The image's size. */
int64_t bmdos_disk_size(struct bmdos_disk *d);

/* What waits goes to the image: if it has waited long enough (once a
   frame), or now. */
void bmdos_disk_tick(void);
void bmdos_disk_flush(void);
/* Notes in the log what was written and read since the last time, if
   anything. */
void bmdos_disk_report(void);

#ifdef __cplusplus
}
#endif

#endif
