/*
 * webjob.c - what the web UI asks of the emulator, with an answer.
 *
 * Changing disks and profiles is the emulator's to do, between frames
 * (handle_requests() in platform.c): the web UI, a Circle task, leaves its
 * request here and waits for the answer, one at a time, as the screen
 * captures' (screen_capture.c). The menu closes for one that changes
 * something. From BMNeXT, through BMAmiga and BMTRS80.
 *
 * The answers are JSON or a line of text. File names in them are as FatFs
 * gives them (code page 850): webui_jobs.cpp makes them UTF-8.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../host.h"
#include "bmdos.h"
#include "media.h"
#include "osd.h"
#include "profiles.h"
#include "webjob.h"

enum { STATE_IDLE, STATE_QUEUED, STATE_WORKING, STATE_DONE, STATE_ABANDONED };
static int state;
static enum bmdos_job job;
static char arg_a[640], arg_b[640];
static int status;
static char answer[48 * 1024];
static size_t answer_length;

static int change_state(int from, int to)
{
	return __atomic_compare_exchange_n(&state, &from, to, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* ---- The web UI's side --------------------------------------------------------- */

int bmdos_job_request(enum bmdos_job what, const char *a, const char *b)
{
	/* Only the web UI's tasks ask, which take turns, so nothing changes an
	   idle state meanwhile. */
	if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != STATE_IDLE)
		return FALSE;
	job = what;
	snprintf(arg_a, sizeof arg_a, "%s", a);
	snprintf(arg_b, sizeof arg_b, "%s", b);
	__atomic_store_n(&state, STATE_QUEUED, __ATOMIC_RELEASE);
	return TRUE;
}

int bmdos_job_result(const char **text, int give_up)
{
	for (;;) {
		int now = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
		if (now == STATE_DONE) {
			*text = answer;
			return status;
		}
		if (!give_up)
			return 0;
		if ((now == STATE_QUEUED && change_state(now, STATE_IDLE))
		    || (now == STATE_WORKING && change_state(now, STATE_ABANDONED))) {
			*text = "The emulator didn't answer.\n";
			return 504;
		}
	}
}

void bmdos_job_release(void)
{
	int reboot = status == 202;
	if (change_state(STATE_DONE, STATE_IDLE) && reboot)
		bmdos_request_power(0);
}

/* ---- Answers -------------------------------------------------------------------- */

static void add(const char *format, ...)
{
	va_list args;
	int n;
	va_start(args, format);
	n = vsnprintf(answer + answer_length, sizeof answer - answer_length, format, args);
	va_end(args);
	if (n > 0)
		answer_length += n;
	if (answer_length >= sizeof answer)
		answer_length = sizeof answer - 1;
}

/* A JSON string. */
static void add_string(const char *s)
{
	add("\"");
	for (; *s != '\0'; s++) {
		unsigned char c = *s;
		if (c == '"' || c == '\\')
			add("\\%c", c);
		else if (c < ' ')
			add("\\u%04x", c);
		else
			add("%c", c);
	}
	add("\"");
}

static int find_drive(const char *id)
{
	int drive;
	for (drive = 0; drive < MEDIA_DRIVES; drive++) {
		struct bmdos_drive d;
		bmdos_media_get(drive, &d);
		if (strcmp(id, d.id) == 0)
			return drive;
	}
	return -1;
}

static void list_media(void)
{
	int drive;
	add("{\"drives\":[");
	for (drive = 0; drive < MEDIA_DRIVES; drive++) {
		struct bmdos_drive d;
		bmdos_media_get(drive, &d);
		add("%s{\"id\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"inserted\":%s,"
		    "\"image\":", drive ? "," : "", d.id, d.name, d.kind,
		    d.image != NULL ? "true" : "false");
		add_string(d.image != NULL ? d.image : "");
		add("}");
	}
	add("]}");
}

static void list_profiles(void)
{
	static struct bmdos_profile list[PROFILES_MAX];
	int n = bmdos_profiles_list(list), i, k;
	add("{\"running\":\"%s\",\"message\":", bmdos_profile_running()->id);
	add_string(bmdos_profiles_message());
	add(",\"profiles\":[");
	for (i = 0; i < n; i++) {
		struct bmdos_profile_summary s;
		size_t start = answer_length;
		bmdos_profile_summary(list[i].id, &s);
		add("%s{\"id\":\"%s\",\"name\":", i ? "," : "", list[i].id);
		add_string(list[i].name);
		add(",\"content\":");
		add_string(s.content);
		add(",\"tags\":[");
		for (k = 0; k < s.tags; k++) {
			add("%s", k ? "," : "");
			add_string(s.tag[k]);
		}
		add("],\"disks\":[");
		for (k = 0; k < s.disks; k++) {
			add("%s{\"drive\":", k ? "," : "");
			add_string(s.disk[k].drive);
			add(",\"image\":");
			add_string(s.disk[k].image);
			add("}");
		}
		add("]}");
		/* The answer has to end properly. */
		if (answer_length > sizeof answer - 8) {
			answer_length = start;
			answer[start] = '\0';
			break;
		}
	}
	add("]}");
}

/* ---- The emulator's side ------------------------------------------------------- */

static int do_job(int updating, char *why, size_t size)
{
	int drive;
	if (updating && job > JOB_PROFILE_LIST) {
		snprintf(why, size, "BMDOS is waiting on its update screen.");
		return 409;
	}
	switch (job) {
	case JOB_MEDIA_LIST:
		list_media();
		return 200;
	case JOB_PROFILE_LIST:
		list_profiles();
		return 200;
	case JOB_INSERT:
	case JOB_EJECT:
		drive = find_drive(arg_a);
		if (drive < 0) {
			snprintf(why, size, "There is no such drive.");
			return 400;
		}
		if (job == JOB_INSERT) {
			LOG("web UI: %s in %s\n", arg_b, arg_a);
			return bmdos_media_insert(drive, arg_b, why, size) ? 200 : 409;
		}
		LOG("web UI: eject %s\n", arg_a);
		return bmdos_media_eject(drive, why, size) ? 200 : 409;
	case JOB_PROFILE_SWITCH:
		return bmdos_profile_switch(arg_a, why, size) ? 202 : 409;
	case JOB_PROFILE_CREATE:
		return bmdos_profile_create(arg_a, why, size) ? 200 : 409;
	case JOB_PROFILE_RENAME:
		return bmdos_profile_rename(arg_a, arg_b, why, size) ? 200 : 409;
	case JOB_PROFILE_DELETE:
		return bmdos_profile_delete(arg_a, why, size) ? 200 : 409;
	}
	return 400;
}

int bmdos_job_pending(void)
{
	return __atomic_load_n(&state, __ATOMIC_ACQUIRE) == STATE_QUEUED && job > JOB_PROFILE_LIST;
}

void bmdos_do_jobs(enum bmdos_job_when when)
{
	char why[200] = "";
	/* The web UI sets the job before the state. */
	if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != STATE_QUEUED
	    || (when == JOBS_MENU && job > JOB_PROFILE_LIST)
	    || !change_state(STATE_QUEUED, STATE_WORKING))
		return;
	answer_length = 0;
	answer[0] = '\0';
	status = do_job(when == JOBS_UPDATING, why, sizeof why);
	if (answer_length == 0)
		add("%s\n", why[0] ? why : "OK");
	if (status >= 400)
		LOG("web UI: %s\n", why);
	/* Given up on meanwhile: nobody collects it. */
	if (!change_state(STATE_WORKING, STATE_DONE)) {
		__atomic_store_n(&state, STATE_IDLE, __ATOMIC_RELEASE);
		if (status == 202)
			bmdos_request_power(0);
	}
}
