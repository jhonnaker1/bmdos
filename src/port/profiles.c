/*
 * profiles.c - profiles: more than one PC on the card.
 *
 * A profile is a PC with its own settings: what it runs (content), the disks
 * in its drives, the gamepads, the mouse's speed and all of DOSBox Pure's
 * settings (its memory, CPU, graphics and sound cards). Main is the one whose
 * settings are in the card's bmdos.cfg, there without any profiles; each of
 * the others has a folder in profiles/:
 *
 *   profiles/<folder>/bmdos.cfg      BMDOS's settings that go with it
 *   profiles/<folder>/profile.txt    its name (name=...)
 *   profiles/active.txt              the one to start (profile=<folder>)
 *
 * The other settings (video, sound, network, FujiNet) stay in the root's
 * bmdos.cfg, the same for all of them, and games and disk images aren't
 * copied: a profile names them where they are. Saved games (dos/saves) go by
 * the content's name, so two profiles that run the same game share them.
 * Changing profile reboots the Pi, as in the rest of the family.
 *
 * The files and what can be done with them are as in BMA800XL's profiles
 * (its src/profiles/, from BMC64's by aminch), BMNeXT's, BMAmiga's and
 * BMTRS80's.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../host.h"
#include "bmdos.h"
#include "profiles.h"

#define FOLDER "profiles"
#define ACTIVE_FILE "active.txt"
#define NAME_FILE "profile.txt"
#define SETTINGS_FILE "bmdos.cfg"

static struct bmdos_profile running = {PROFILE_MAIN, "Main"};
static char message[120];

const struct bmdos_profile *bmdos_profile_running(void)
{
	return &running;
}

const char *bmdos_profiles_message(void)
{
	return message;
}

static int is_main(const char *id)
{
	return strcmp(id, PROFILE_MAIN) == 0;
}

/* A profile's folder: lower case letters, digits and "-". */
static int valid_id(const char *id)
{
	size_t n = strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-");
	return n > 0 && n <= PROFILE_ID_MAX && id[n] == '\0';
}

/* FILE of profile ID; Main's are in the card's root. */
static void profile_path(const char *id, const char *file, char *path, size_t size)
{
	char name[sizeof FOLDER + 1 + PROFILE_ID_MAX + 1 + 32];
	if (is_main(id))
		snprintf(name, sizeof name, "%s", file);
	else
		snprintf(name, sizeof name, "%s/%s%s%s", FOLDER, id, file[0] ? "/" : "", file);
	bmdos_card_path(path, size, "", name);
}

static int file_exists(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* ---- The settings ---------------------------------------------------------------- */

/* The settings a profile has of its own: these, and every one of DOSBox
   Pure's, whatever it has. */
static const char *const keys[] = {
	"content", "floppy", "cd", "pad1_type", "pad2_type", "mouse_speed", NULL
};
#define CORE_PREFIX "dosbox_pure_"

/* The running profile's, unless it is Main. */
#define VALUES_MAX 128
#define NAME_SIZE 48     /* as src/options.h's */
#define VALUE_SIZE 520
static struct setting {
	char name[NAME_SIZE], value[VALUE_SIZE];
} values[VALUES_MAX];
static int n_values;

static int is_own(const char *name)
{
	int k;
	for (k = 0; keys[k] != NULL; k++)
		if (strcmp(name, keys[k]) == 0)
			return TRUE;
	return strncmp(name, CORE_PREFIX, sizeof CORE_PREFIX - 1) == 0;
}

static struct setting *find_value(const char *name)
{
	int i;
	for (i = 0; i < n_values; i++)
		if (strcmp(values[i].name, name) == 0)
			return &values[i];
	return NULL;
}

/* FALSE if it is too long, or there is no room. */
static int set_value(const char *name, const char *value)
{
	struct setting *s = find_value(name);
	if (strlen(name) >= NAME_SIZE || strlen(value) >= VALUE_SIZE)
		return FALSE;
	if (s == NULL) {
		if (n_values == VALUES_MAX)
			return FALSE;
		s = &values[n_values++];
		strcpy(s->name, name);
	}
	/* VALUE may be the setting itself. */
	memmove(s->value, value, strlen(value) + 1);
	return TRUE;
}

const char *bmdos_setting(const char *name, const char *default_value)
{
	const struct setting *s;
	if (is_main(running.id) || !is_own(name))
		return host_option(name, default_value);
	s = find_value(name);
	return s != NULL ? s->value : default_value;
}

int bmdos_setting_int(const char *name, int default_value)
{
	const char *value = bmdos_setting(name, NULL);
	return value != NULL && *value != '\0' ? atoi(value) : default_value;
}

/* ---- Small files of name=value lines ----------------------------------------- */

/* LINE as a name and its value, trimmed; FALSE if it isn't name=value. */
static int parse_pair(char *line, char **name, char **value)
{
	char *p = line + strspn(line, " \t"), *eq = strchr(p, '='), *end;
	if (*p == '#' || eq == NULL)
		return FALSE;
	for (end = eq; end > p && strchr(" \t", end[-1]) != NULL; end--)
		;
	*end = '\0';
	*name = p;
	p = eq + 1 + strspn(eq + 1, " \t");
	for (end = p + strlen(p); end > p && strchr(" \t\r\n", end[-1]) != NULL; end--)
		;
	*end = '\0';
	*value = p;
	return TRUE;
}

/* The next name=value line of F; FALSE at its end. */
static int read_pair(FILE *f, char *line, size_t size, char **name, char **value)
{
	while (fgets(line, (int) size, f) != NULL)
		if (parse_pair(line, name, value))
			return TRUE;
	return FALSE;
}

/* A file is replaced by taking it away and giving the new one its name
   (FatFs doesn't rename over a file): if the power went in between, the new
   one is there under its temporary name. */
static FILE *open_pairs(const char *path)
{
	char temp[600];
	if (!file_exists(path)) {
		snprintf(temp, sizeof temp, "%s.new", path);
		if (file_exists(temp))
			rename(temp, path);
	}
	return fopen(path, "r");
}

static int read_value(const char *path, const char *key, char *value, size_t size)
{
	char line[NAME_SIZE + VALUE_SIZE + 8], *name, *v;
	int found = FALSE;
	FILE *f = open_pairs(path);
	if (f == NULL)
		return FALSE;
	while (read_pair(f, line, sizeof line, &name, &v))
		if (strcmp(name, key) == 0) {
			snprintf(value, size, "%s", v);
			found = TRUE;
		}
	fclose(f);
	return found;
}

/* A file is written whole under a temporary name, then put in place of the
   old one. */
static FILE *start_pairs(const char *path, char *temp, size_t size)
{
	snprintf(temp, size, "%s.new", path);
	return fopen(temp, "w");
}

static int finish_pairs(FILE *f, int ok, const char *temp, const char *path)
{
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		unlink(temp);
		return FALSE;
	}
	unlink(path);
	return rename(temp, path) == 0;
}

static int write_value(const char *path, const char *key, const char *value)
{
	char temp[600];
	FILE *f = start_pairs(path, temp, sizeof temp);
	if (f == NULL)
		return FALSE;
	return finish_pairs(f, fprintf(f, "%s=%s\n", key, value) > 0, temp, path);
}

static int write_active(const char *id)
{
	char path[512];
	bmdos_card_path(path, sizeof path, "", FOLDER);
	mkdir(path, 0777);
	bmdos_card_path(path, sizeof path, FOLDER, ACTIVE_FILE);
	return write_value(path, "profile", id);
}

/* One of the PC's settings as it is now, if it has been set. */
static int write_setting(FILE *f, const char *name)
{
	const char *value = bmdos_setting(name, NULL);
	return value == NULL || fprintf(f, "%s=%s\n", name, value) > 0;
}

/* The PC's own settings, as they are now, into profile ID's file. */
static int write_settings(const char *id)
{
	char path[512], temp[600];
	FILE *f;
	int ok = TRUE, i;
	profile_path(id, SETTINGS_FILE, path, sizeof path);
	f = start_pairs(path, temp, sizeof temp);
	if (f == NULL)
		return FALSE;
	if (is_main(running.id)) {
		for (i = 0; keys[i] != NULL; i++)
			ok = write_setting(f, keys[i]) && ok;
		for (i = 0; i < bmdos_options_count(); i++)
			if (is_own(bmdos_option_key(i)))
				ok = write_setting(f, bmdos_option_key(i)) && ok;
	} else {
		/* All of its file's, with any that this DOSBox Pure hasn't. */
		for (i = 0; i < n_values; i++)
			ok = fprintf(f, "%s=%s\n", values[i].name, values[i].value) > 0 && ok;
	}
	return finish_pairs(f, ok, temp, path);
}

static int read_settings(const char *id)
{
	char path[512], line[NAME_SIZE + VALUE_SIZE + 8], *name, *v;
	FILE *f;
	profile_path(id, SETTINGS_FILE, path, sizeof path);
	f = open_pairs(path);
	if (f == NULL)
		return FALSE;
	n_values = 0;
	while (read_pair(f, line, sizeof line, &name, &v))
		if (is_own(name) && !set_value(name, v))
			LOG("%s: no room for %s\n", path, name);
	fclose(f);
	return TRUE;
}

int bmdos_setting_save(const char *name, const char *value)
{
	if (is_main(running.id) || !is_own(name))
		return host_option_set(name, value) && host_options_save();
	return set_value(name, value) && write_settings(running.id);
}

/* ---- The list ------------------------------------------------------------------ */

/* Printable ASCII, without spaces at the ends. */
static int valid_name(const char *name, char *why, size_t size)
{
	size_t n = strlen(name), i;
	for (i = 0; i < n; i++)
		if ((unsigned char) name[i] < ' ' || (unsigned char) name[i] > '~')
			break;
	if (n == 0 || n > PROFILE_NAME_MAX || i < n || name[0] == ' ' || name[n - 1] == ' ') {
		snprintf(why, size, "A profile's name is 1 to %d plain letters, digits and signs.",
		         PROFILE_NAME_MAX);
		return FALSE;
	}
	return TRUE;
}

static int read_profile(const char *id, struct bmdos_profile *p)
{
	char path[512], ignored[8];
	if (!valid_id(id))
		return FALSE;
	snprintf(p->id, sizeof p->id, "%s", id);
	if (is_main(id)) {
		strcpy(p->name, "Main");
		return TRUE;
	}
	profile_path(id, NAME_FILE, path, sizeof path);
	return read_value(path, "name", p->name, sizeof p->name)
	       && valid_name(p->name, ignored, sizeof ignored);
}

static int by_name(const void *a, const void *b)
{
	const struct bmdos_profile *x = a, *y = b;
	int order = strcasecmp(x->name, y->name);
	return order != 0 ? order : strcmp(x->id, y->id);
}

int bmdos_profiles_list(struct bmdos_profile list[PROFILES_MAX])
{
	char path[512];
	struct dirent *e;
	DIR *dir;
	int n = 1;
	read_profile(PROFILE_MAIN, &list[0]);
	bmdos_card_path(path, sizeof path, "", FOLDER);
	dir = opendir(path);
	if (dir == NULL)
		return n;
	while (n < PROFILES_MAX && (e = readdir(dir)) != NULL)
		if (!is_main(e->d_name) && read_profile(e->d_name, &list[n]))
			n++;
	closedir(dir);
	qsort(list + 1, n - 1, sizeof list[0], by_name);
	return n;
}

static void copy_name(char *out, size_t size, const char *path)
{
	const char *slash = strrchr(path, '/');
	snprintf(out, size, "%.127s", slash != NULL ? slash + 1 : path);
}

static void add_tag(struct bmdos_profile_summary *s, const char *text)
{
	if (s->tags < PROFILE_TAGS_MAX)
		snprintf(s->tag[s->tags++], sizeof s->tag[0], "%.23s", text);
}

/* Its settings as they were kept, the running profile's too. */
void bmdos_profile_summary(const char *id, struct bmdos_profile_summary *s)
{
	char path[512], line[NAME_SIZE + VALUE_SIZE + 8], *name, *value;
	FILE *f;
	memset(s, 0, sizeof *s);
	profile_path(id, SETTINGS_FILE, path, sizeof path);
	f = fopen(path, "r");
	if (f == NULL)
		return;
	while (read_pair(f, line, sizeof line, &name, &value)) {
		if (value[0] == '\0')
			continue;
		if (strcmp(name, "content") == 0) {
			copy_name(s->content, sizeof s->content, value);
		} else if ((strcmp(name, "floppy") == 0 || strcmp(name, "cd") == 0)
		           && s->disks < PROFILE_DISKS_MAX) {
			strcpy(s->disk[s->disks].drive, name[0] == 'f' ? "A:" : "CD");
			copy_name(s->disk[s->disks].image, sizeof s->disk[0].image, value);
			s->disks++;
		} else if (strcmp(name, CORE_PREFIX "machine") == 0) {
			static const char *const machines[][2] = {
				{"svga", "SVGA"}, {"vga", "VGA"}, {"ega", "EGA"}, {"cga", "CGA"},
				{"tandy", "Tandy"}, {"hercules", "Hercules"}, {"pcjr", "PCjr"}
			};
			unsigned i;
			for (i = 0; i < sizeof machines / sizeof machines[0]; i++)
				if (strcmp(value, machines[i][0]) == 0)
					add_tag(s, machines[i][1]);
		} else if (strcmp(name, CORE_PREFIX "memory_size") == 0 && atoi(value) > 0) {
			char text[24];
			snprintf(text, sizeof text, "%d MB", atoi(value));
			add_tag(s, text);
		} else if (strcmp(name, CORE_PREFIX "cycles") == 0) {
			char text[24];
			if (atoi(value) > 0)
				snprintf(text, sizeof text, "%d cycles", atoi(value));
			else
				snprintf(text, sizeof text, "%.16s cycles", value);
			add_tag(s, text);
		}
	}
	fclose(f);
}

/* ---- Starting and changing ------------------------------------------------------ */

void bmdos_profiles_start(void)
{
	char path[512], id[PROFILE_ID_MAX + 2];
	struct bmdos_profile p;
	bmdos_card_path(path, sizeof path, FOLDER, ACTIVE_FILE);
	if (read_value(path, "profile", id, sizeof id) && !is_main(id)) {
		if (read_profile(id, &p) && read_settings(id)) {
			running = p;
		} else {
			snprintf(message, sizeof message, "Profile %s can't be read: started Main", id);
			LOG("%s\n", message);
		}
	}
	LOG("profile %s\n", running.name);
}

static int cannot_write(char *why, size_t size)
{
	snprintf(why, size, "The SD card can't be written to.");
	return FALSE;
}

static int no_such_profile(char *why, size_t size)
{
	snprintf(why, size, "There is no such profile.");
	return FALSE;
}

int bmdos_profile_switch(const char *id, char *why, size_t size)
{
	char path[512];
	struct bmdos_profile p;
	if (strcmp(id, running.id) == 0) {
		snprintf(why, size, "%s is already running.", running.name);
		return FALSE;
	}
	if (!read_profile(id, &p))
		return no_such_profile(why, size);
	profile_path(id, SETTINGS_FILE, path, sizeof path);
	if (!is_main(id) && !file_exists(path)) {
		snprintf(why, size, "%s has no settings (bmdos.cfg).", p.name);
		return FALSE;
	}
	if (!write_active(id))
		return cannot_write(why, size);
	LOG("to profile %s\n", p.name);
	return TRUE;
}

/* A folder for NAME that isn't there yet, as "doom" or "doom-2". */
static int new_id(const char *name, char id[PROFILE_ID_MAX + 1])
{
	char base[PROFILE_ID_MAX + 1], path[512];
	struct stat st;
	int n = 0, i;
	for (; *name != '\0' && n < PROFILE_ID_MAX - 3; name++) {
		if (*name >= 'A' && *name <= 'Z')
			base[n++] = *name - 'A' + 'a';
		else if ((*name >= 'a' && *name <= 'z') || (*name >= '0' && *name <= '9'))
			base[n++] = *name;
		else if (n > 0 && base[n - 1] != '-')
			base[n++] = '-';
	}
	while (n > 0 && base[n - 1] == '-')
		n--;
	base[n] = '\0';
	if (n == 0)
		strcpy(base, "profile");
	for (i = 1; i < 100; i++) {
		if (i == 1)
			snprintf(id, PROFILE_ID_MAX + 1, "%s", base);
		else
			snprintf(id, PROFILE_ID_MAX + 1, "%.*s-%d", PROFILE_ID_MAX - 3, base, i);
		profile_path(id, "", path, sizeof path);
		if (!is_main(id) && stat(path, &st) != 0)
			return TRUE;
	}
	return FALSE;
}

static void remove_files(const char *id)
{
	static const char *const files[] = {SETTINGS_FILE, NAME_FILE};
	static const char *const ends[] = {"", ".bak", ".new"};
	char path[512], name[40];
	unsigned i, k;
	for (i = 0; i < sizeof files / sizeof files[0]; i++)
		for (k = 0; k < sizeof ends / sizeof ends[0]; k++) {
			snprintf(name, sizeof name, "%s%s", files[i], ends[k]);
			profile_path(id, name, path, sizeof path);
			unlink(path);
		}
	/* The folder stays if there is something else in it. */
	profile_path(id, "", path, sizeof path);
	rmdir(path);
}

/* Makes the folder and files of a new profile called NAME, with the settings
   as they are: its id in ID. */
static int make_profile(const char *name, char id[PROFILE_ID_MAX + 1], char *why, size_t size)
{
	char path[512];
	bmdos_card_path(path, sizeof path, "", FOLDER);
	mkdir(path, 0777);
	if (!new_id(name, id))
		return cannot_write(why, size);
	profile_path(id, "", path, sizeof path);
	if (mkdir(path, 0777) != 0)
		return cannot_write(why, size);
	profile_path(id, NAME_FILE, path, sizeof path);
	if (!write_value(path, "name", name) || !write_settings(id)) {
		remove_files(id);
		return cannot_write(why, size);
	}
	return TRUE;
}

int bmdos_profile_create(const char *name, char *why, size_t size)
{
	struct bmdos_profile p;
	if (!valid_name(name, why, size))
		return FALSE;
	snprintf(p.name, sizeof p.name, "%s", name);
	if (!make_profile(name, p.id, why, size))
		return FALSE;
	if (!read_settings(p.id) || !write_active(p.id)) {
		remove_files(p.id);
		/* The running one's settings again, if they were replaced. */
		if (!is_main(running.id))
			read_settings(running.id);
		return cannot_write(why, size);
	}
	running = p;
	LOG("new profile %s\n", p.name);
	return TRUE;
}

int bmdos_profile_rename(const char *id, const char *name, char *why, size_t size)
{
	struct bmdos_profile p;
	char path[512];
	if (is_main(id)) {
		snprintf(why, size, "Main keeps its name.");
		return FALSE;
	}
	if (!read_profile(id, &p))
		return no_such_profile(why, size);
	if (!valid_name(name, why, size))
		return FALSE;
	profile_path(id, NAME_FILE, path, sizeof path);
	if (!write_value(path, "name", name))
		return cannot_write(why, size);
	if (strcmp(id, running.id) == 0)
		snprintf(running.name, sizeof running.name, "%s", name);
	return TRUE;
}

int bmdos_profile_delete(const char *id, char *why, size_t size)
{
	struct bmdos_profile p;
	if (is_main(id) || strcmp(id, running.id) == 0) {
		snprintf(why, size, is_main(id) ? "Main can't be deleted."
		                                : "The running profile can't be deleted.");
		return FALSE;
	}
	if (!read_profile(id, &p))
		return no_such_profile(why, size);
	remove_files(id);
	if (read_profile(id, &p))
		return cannot_write(why, size);
	LOG("deleted profile %s\n", id);
	return TRUE;
}
