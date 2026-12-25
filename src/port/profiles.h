/*
 * profiles.h - profiles: more than one PC on the card (profiles.c).
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMDOS_PROFILES_H_
#define BMDOS_PROFILES_H_

#include <stddef.h>

#define PROFILE_MAIN "main"
#define PROFILE_ID_MAX 32
#define PROFILE_NAME_MAX 32
#define PROFILES_MAX 64

struct bmdos_profile {
	char id[PROFILE_ID_MAX + 1];      /* its folder in profiles/, or "main" */
	char name[PROFILE_NAME_MAX + 1];
};

/* What a profile sets up. */
#define PROFILE_DISKS_MAX 2        /* the floppy and CD drives */
#define PROFILE_TAGS_MAX 6
struct bmdos_profile_summary {
	char content[128];                /* the name of what it runs, "" for nothing */
	int tags;
	char tag[PROFILE_TAGS_MAX][24];   /* "SVGA", "32 MB" */
	int disks;
	struct {
		char drive[8];                /* "A:", "CD" */
		char image[128];              /* its name, without the folder */
	} disk[PROFILE_DISKS_MAX];
};

/* The settings, in place of host_option() and the others (host.h): the PC's
   own (its content and disks, gamepads, mouse speed and DOSBox Pure's
   settings) are the running profile's, all the others the card's
   bmdos.cfg's. */
const char *bmdos_setting(const char *name, const char *default_value);
int bmdos_setting_int(const char *name, int default_value);
/* Changes a setting and saves it. FALSE if it can't be. */
int bmdos_setting_save(const char *name, const char *value);

/* At boot, before any of the settings are used: the profile to start with. */
void bmdos_profiles_start(void);
/* Something to tell about it ("" if not): the one chosen couldn't be used. */
const char *bmdos_profiles_message(void);

const struct bmdos_profile *bmdos_profile_running(void);
/* Main, then the others by name. Returns how many. */
int bmdos_profiles_list(struct bmdos_profile list[PROFILES_MAX]);
void bmdos_profile_summary(const char *id, struct bmdos_profile_summary *s);

/* Each FALSE if it can't be done, with the reason in WHY. */

/* ID's PC is the one from the next reboot, which is the caller's to ask
   for (bmdos_request_power()). */
int bmdos_profile_switch(const char *id, char *why, size_t size);
/* A new profile with the settings as they are, which the PC goes on
   running as. */
int bmdos_profile_create(const char *name, char *why, size_t size);
int bmdos_profile_rename(const char *id, const char *name, char *why, size_t size);
int bmdos_profile_delete(const char *id, char *why, size_t size);

#endif /* BMDOS_PROFILES_H_ */
