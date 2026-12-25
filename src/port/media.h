/*
 * media.h - the PC's floppy and CD drives and what is in them (media.c).
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMDOS_MEDIA_H_
#define BMDOS_MEDIA_H_

#include <stddef.h>

#include "bmdos.h"

enum { MEDIA_FLOPPY, MEDIA_CD, MEDIA_DRIVES };

/* The image types each takes (lower case, NULL at the end). */
extern const char *const bmdos_floppy_exts[];
extern const char *const bmdos_cd_exts[];

struct bmdos_drive {
	char id[8];          /* "floppy", "cd" */
	char name[24];       /* "Floppy (A:)", "CD (D:)" */
	const char *kind;    /* "floppy" or "cd" */
	char letter;
	const char *image;   /* the image's name, NULL if there is none in */
};

void bmdos_media_get(int drive, struct bmdos_drive *d);

/* Puts the image PATH in DRIVE, in place of the one there, or takes that out,
   as the PC runs. It stays in when the PC starts again, until other content
   is chosen. FALSE if it can't be done, with the reason in WHY. */
int bmdos_media_insert(int drive, const char *path, char *why, size_t size);
int bmdos_media_eject(int drive, char *why, size_t size);

/* The images DOSBox Pure knows of for DRIVE (those in the content's ZIP or
   its .m3u, and those put in before): the Nth's name, and its number for
   bmdos_media_insert_known(). FALSE if there are no more. */
int bmdos_media_known(int drive, int n, const char **name, unsigned *index);
int bmdos_media_insert_known(int drive, unsigned index, char *why, size_t size);

/* RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE (platform.c). */
struct retro_disk_control_ext_callback;
void bmdos_media_interface(const struct retro_disk_control_ext_callback *cb);
/* The PC has started (or, with 0, stopped): the disks kept are put in. */
void bmdos_media_started(int running);
/* Other content was chosen: the disks aren't for it. */
void bmdos_media_forget(void);
/* The USB stick whose files start with ROOT was pulled out. */
void bmdos_media_stick_out(const char *root);

#endif /* BMDOS_MEDIA_H_ */
