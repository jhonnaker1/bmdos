/*
 * media.c - putting disks in the PC's floppy and CD drives and taking them
 * out as it runs, for the menu (menu.c) and the web UI (webjob.c).
 *
 * DOSBox Pure swaps disks through libretro's disk control interface: a list
 * of images, one of them "current", which can be put in or taken out. Which
 * drive that is follows from the image: a floppy goes in A:, a CD in D:.
 * What is in which drive it tells BMDOS itself
 * (src/patches/dosbox_pure_disk_drives_patch.diff). The images in the
 * content's ZIP are on the list from the start; one from the card or a USB
 * stick is added to it.
 *
 * Only floppies and CDs: a hard disk can't be changed under a running PC, and
 * is content (Run a Game or Program).
 *
 * The disks put in from the card are kept in bmdos.cfg (floppy=, cd=), so
 * they are in after a restart, until other content is chosen.
 *
 * The web UI's side of it is BMNeXT's, through BMAmiga and BMTRS80.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "libretro.h"

#include "../host.h"
#include "bmdos.h"
#include "media.h"
#include "profiles.h"

const char *const bmdos_floppy_exts[] = {"img", "ima", NULL};
const char *const bmdos_cd_exts[] = {"iso", "cue", "chd", "ins", NULL};

/* The largest floppy, 2.88 MB: DOSBox takes a larger image for a hard disk. */
#define FLOPPY_MAX (2880 * 1024L)

/* DOSBox Pure (the patch above). */
int bmdos_core_image(unsigned index, char *drive, int *is_cd, const char **path,
                     const char **label);
int bmdos_core_drive_used(char drive);

static struct retro_disk_control_ext_callback control;
static int have_control, running;

static const char *const settings[MEDIA_DRIVES] = {"floppy", "cd"};

void bmdos_media_interface(const struct retro_disk_control_ext_callback *cb)
{
	have_control = cb != NULL;
	if (cb != NULL)
		control = *cb;
}

/* Whether an image in drive LETTER is in DRIVE: floppies are in A: and B:, CDs
   from D: on. Hard disk images can be in any from C:. */
static int in_drive(int drive, char letter, int is_cd)
{
	return drive == MEDIA_FLOPPY ? letter == 'A' || letter == 'B' : letter >= 'D' && is_cd;
}

/* The image in DRIVE: its number, or -1. */
static int image_in(int drive, char *letter, const char **path, const char **label)
{
	unsigned i;
	int is_cd;
	if (!running)
		return -1;
	for (i = 0; bmdos_core_image(i, letter, &is_cd, path, label); i++)
		if (*letter != 0 && in_drive(drive, *letter, is_cd))
			return (int) i;
	return -1;
}

/* Where a CD goes: D:, or the first drive after it that is free if that is
   something else (a hard disk image, a folder). */
static char cd_letter(void)
{
	char letter;
	for (letter = 'D'; running && letter < 'Y' && bmdos_core_drive_used(letter); letter++)
		;
	return letter;
}

void bmdos_media_get(int drive, struct bmdos_drive *d)
{
	const char *path = NULL, *label = NULL;
	char letter = 0;
	int i;
	memset(d, 0, sizeof *d);
	i = image_in(drive, &letter, &path, &label);
	if (i < 0)
		letter = drive == MEDIA_FLOPPY ? 'A' : cd_letter();
	d->letter = letter;
	d->kind = settings[drive];
	snprintf(d->id, sizeof d->id, "%s", settings[drive]);
	snprintf(d->name, sizeof d->name, "%s (%c:)", drive == MEDIA_FLOPPY ? "Floppy" : "CD", letter);
	d->image = i >= 0 ? label : NULL;
}

static int has_ext(const char *path, const char *const exts[])
{
	const char *slash = strrchr(path, '/');
	const char *dot = strrchr(slash != NULL ? slash : path, '.');
	int i;
	for (i = 0; dot != NULL && exts[i] != NULL; i++)
		if (strcasecmp(dot + 1, exts[i]) == 0)
			return TRUE;
	return FALSE;
}

/* Whether PATH can go in DRIVE; if not, WHY says so. */
static int usable(int drive, const char *path, char *why, size_t size)
{
	struct stat st;
	if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) {
		snprintf(why, size, "The file can't be read.");
		return FALSE;
	}
	if (!has_ext(path, drive == MEDIA_FLOPPY ? bmdos_floppy_exts : bmdos_cd_exts)) {
		snprintf(why, size, "Not an image for that drive.");
		return FALSE;
	}
	if (st.st_size == 0) {
		snprintf(why, size, "The file is empty.");
		return FALSE;
	}
	if (drive == MEDIA_FLOPPY && st.st_size > FLOPPY_MAX) {
		snprintf(why, size, "That is a hard disk image: run it instead.");
		return FALSE;
	}
	return TRUE;
}

/* The disk put in from the card is kept for the next start ("" for none). */
static void keep(int drive, const char *path)
{
	if (strcmp(bmdos_setting(settings[drive], ""), path) != 0)
		bmdos_setting_save(settings[drive], path);
}

static int not_running(char *why, size_t size)
{
	snprintf(why, size, "The PC isn't running.");
	return FALSE;
}

/* Takes out what is in DRIVE; FALSE if it stays. */
static int take_out(int drive)
{
	const char *path, *label;
	char letter;
	int i = image_in(drive, &letter, &path, &label);
	if (i < 0)
		return TRUE;
	control.set_image_index((unsigned) i);
	control.set_eject_state(true);
	return image_in(drive, &letter, &path, &label) < 0;
}

/* Puts image INDEX of DOSBox Pure's list in its drive. */
static int put_in(int drive, unsigned index, char *why, size_t size)
{
	const char *path, *label;
	char letter;
	int is_cd;
	if (!take_out(drive) || !control.set_image_index(index)
	    || !control.set_eject_state(false)
	    || !bmdos_core_image(index, &letter, &is_cd, &path, &label) || letter == 0) {
		snprintf(why, size, "DOSBox Pure can't use the image.");
		return FALSE;
	}
	LOG("%s in drive %c:\n", label, letter);
	return TRUE;
}

/* Adds PATH to DOSBox Pure's list, or finds it there: its number, or -1. */
static int add_image(int drive, const char *path)
{
	struct retro_game_info info;
	const char *known, *label;
	char name[640], letter;
	unsigned i;
	int is_cd;
	/* A CD where D: isn't free says its drive ("#E", DOSBox Pure's). */
	char cd = drive == MEDIA_CD ? cd_letter() : 'D';
	if (cd != 'D')
		snprintf(name, sizeof name, "%s#%c", path, cd);
	else
		snprintf(name, sizeof name, "%s", path);
	for (i = 0; bmdos_core_image(i, &letter, &is_cd, &known, &label); i++)
		if (strcmp(known, name) == 0)
			return (int) i;
	if (!control.add_image_index())
		return -1;
	i = control.get_num_images() - 1;
	memset(&info, 0, sizeof info);
	info.path = name;
	/* The new one is made the current one first: replacing an image takes
	   out the current one, whichever is replaced. */
	if (!control.set_image_index(i) || !control.replace_image_index(i, &info))
		return -1;
	return (int) i;
}

int bmdos_media_insert(int drive, const char *path, char *why, size_t size)
{
	int i;
	if (drive < 0 || drive >= MEDIA_DRIVES) {
		snprintf(why, size, "There is no such drive.");
		return FALSE;
	}
	if (!running || !have_control)
		return not_running(why, size);
	if (!usable(drive, path, why, size))
		return FALSE;
	/* Out first, so that the drive it was in is free. */
	take_out(drive);
	i = add_image(drive, path);
	if (i < 0) {
		snprintf(why, size, "DOSBox Pure can't use the image.");
		return FALSE;
	}
	if (!put_in(drive, (unsigned) i, why, size)) {
		/* Not one to offer again. */
		if (control.get_num_images() > 1)
			control.replace_image_index((unsigned) i, NULL);
		keep(drive, "");
		return FALSE;
	}
	keep(drive, path);
	return TRUE;
}

int bmdos_media_eject(int drive, char *why, size_t size)
{
	struct bmdos_drive d;
	if (drive < 0 || drive >= MEDIA_DRIVES) {
		snprintf(why, size, "There is no such drive.");
		return FALSE;
	}
	if (!running || !have_control)
		return not_running(why, size);
	bmdos_media_get(drive, &d);
	if (d.image == NULL) {
		snprintf(why, size, "There is nothing in it.");
		return FALSE;
	}
	if (!take_out(drive)) {
		snprintf(why, size, "DOSBox Pure didn't take it out.");
		return FALSE;
	}
	LOG("drive %c: is empty\n", d.letter);
	keep(drive, "");
	return TRUE;
}

/* Whether DOSBox Pure's image PATH is a floppy's: it is one of the card's
   that isn't too large, or in the content (where its size isn't known: a hard
   disk image there is listed too). */
static int floppy_image(const char *path)
{
	struct stat st;
	return has_ext(path, bmdos_floppy_exts)
	       && (path[0] == '$' || stat(path, &st) != 0 || st.st_size <= FLOPPY_MAX);
}

int bmdos_media_known(int drive, int n, const char **name, unsigned *index)
{
	const char *path;
	char letter;
	unsigned i;
	int is_cd;
	if (!running || !have_control)
		return FALSE;
	for (i = 0; bmdos_core_image(i, &letter, &is_cd, &path, name); i++)
		if (letter == 0 && (drive == MEDIA_CD ? is_cd : floppy_image(path)) && n-- == 0) {
			*index = i;
			return TRUE;
		}
	return FALSE;
}

int bmdos_media_insert_known(int drive, unsigned index, char *why, size_t size)
{
	const char *path, *label;
	char letter, on_card[640];
	int is_cd;
	if (!running || !have_control)
		return not_running(why, size);
	if (!bmdos_core_image(index, &letter, &is_cd, &path, &label)) {
		snprintf(why, size, "There is no such image.");
		return FALSE;
	}
	/* One from the card is kept, without the drive add_image() may have put
	   after its name; "$C:\..." is in the content. */
	snprintf(on_card, sizeof on_card, "%s", path[0] == '$' ? "" : path);
	if (strlen(on_card) > 2 && on_card[strlen(on_card) - 2] == '#')
		on_card[strlen(on_card) - 2] = '\0';
	if (on_card[0] != '\0')
		return bmdos_media_insert(drive, on_card, why, size);
	if (!put_in(drive, index, why, size))
		return FALSE;
	keep(drive, "");
	return TRUE;
}

void bmdos_media_started(int now_running)
{
	int drive;
	running = now_running;
	if (!running || !have_control)
		return;
	for (drive = 0; drive < MEDIA_DRIVES; drive++) {
		char path[600], why[80];
		snprintf(path, sizeof path, "%s", bmdos_setting(settings[drive], ""));
		if (path[0] == '\0')
			continue;
		/* One that isn't there now (on a USB stick) stays kept. */
		if (!usable(drive, path, why, sizeof why)
		    || !bmdos_media_insert(drive, path, why, sizeof why))
			LOG("%s isn't in the %s drive: %s\n", path, settings[drive], why);
	}
}

void bmdos_media_forget(void)
{
	int drive;
	for (drive = 0; drive < MEDIA_DRIVES; drive++)
		keep(drive, "");
}

void bmdos_media_stick_out(const char *root)
{
	int drive;
	if (!running || !have_control || root == NULL)
		return;
	for (drive = 0; drive < MEDIA_DRIVES; drive++) {
		const char *path, *label;
		char letter;
		if (image_in(drive, &letter, &path, &label) >= 0
		    && strncmp(path, root, strlen(root)) == 0 && take_out(drive))
			LOG("drive %c: is empty: its disk was on the USB stick\n", letter);
	}
}
