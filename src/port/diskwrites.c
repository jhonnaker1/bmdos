/*
 * diskwrites.c - disk images' writes, gathered into big ones, and their
 * reads, fetched ahead.
 *
 * DOSBox writes a disk image a sector (512 bytes) at a time, and stdio
 * passed them on 1 KB at a time. An SD card takes 2 to 3 ms for each write
 * and not much more for a far bigger one, and the PC waits for it: a
 * megabyte written by MS-DOS on its hard disk image stopped the PC for
 * about 2.6 s.
 *
 * Writes that follow one another are kept, up to WRITE_SIZE, and written
 * together. There are RUNS such runs, because a file's sectors come with
 * its FAT's and directory's in between (DOSBox's own DOS writes both FATs
 * again for each cluster), which are then written once instead of each
 * time. All of them are written when one is full, when a write fits in
 * none, when what is in them is wanted with what isn't, when the first is
 * WRITE_DELAY old (bmdos_disk_tick(), once a frame and in the menu), before
 * the files are synced (once a second, and before the Pi is switched off or
 * restarted), when another image is written and when the image is closed.
 * The run written to last goes last: a FAT follows the sectors it is about.
 *
 * Reads: a sector at a time too, 1 KB from the card for each two, 0.25 ms
 * each: as Windows 98 started on a Pi 5, 10000 of them took 2.5 of 10 s.
 * Most go on from the one before, so READ_FIRST bytes are read at first and
 * twice as many each time the reads go on past them, up to READ_SIZE, into
 * one of WINDOWS windows (the one gone on from, or the one used longest
 * ago). A recording of Windows 98 starting, with the card's times on the
 * Pi, chose the sizes: a third of the time; bigger ones cost more than they
 * save. What is written is written in the windows too, so they are never
 * older than the image with what waits.
 *
 * After BMNeXT's diskcache.c.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../host.h"
#include "bmdos.h"
#include "diskwrites.h"

#ifndef WRITE_SIZE
#define WRITE_SIZE  (64 * 1024)
#endif
#define RUNS        8
#define WRITE_DELAY 0.100

struct bmdos_disk {
	FILE *f;
	/* Where F is after a read, for the next one to go on without a seek
	   (which empties stdio's buffer); -1 after a write. */
	int64_t at;
};

/* What was written and isn't in the image yet: LENGTH bytes at START, in
   COUNT runs of one image, none over another. */
static struct run {
	int64_t start;
	size_t length;
	unsigned last; /* when it was written to last */
	uint8_t data[WRITE_SIZE] __attribute__((aligned(64)));
} runs[RUNS];
static struct bmdos_disk *pending;

#ifndef READ_SIZE
#define READ_SIZE   (32 * 1024)
#endif
#define READ_FIRST  (4 * 1024)
#define WINDOWS     8

/* What was read of the images: LENGTH bytes at START of D (NULL: none). */
static struct window {
	struct bmdos_disk *d;
	int64_t start;
	size_t length;
	size_t asked;  /* how many were asked for */
	unsigned last; /* when it was used last */
	uint8_t data[READ_SIZE] __attribute__((aligned(64)));
} windows[WINDOWS];
static int count;
static double since;

/* For the log. */
static unsigned written, pieces;
static unsigned long long bytes;
static double waited, longest;
static unsigned reads, fetches;
static unsigned long long read_bytes, fetched_bytes;
static double read_waited, read_longest;

/* Forgets what was read of D, or of every image but D. */
static void forget(const struct bmdos_disk *d, int others)
{
	int i;
	for (i = 0; i < WINDOWS; i++)
		if ((windows[i].d == d) != others)
			windows[i].d = NULL;
}

/* Copies what FROM (FROM_SIZE bytes at FROM_START) has of the SIZE bytes at
   START to TO. */
static void lay_over(uint8_t *to, int64_t start, size_t size,
                     const uint8_t *from, int64_t from_start, size_t from_size)
{
	int64_t first = start > from_start ? start : from_start;
	int64_t end = start + (int64_t) size, from_end = from_start + (int64_t) from_size;
	if (end > from_end)
		end = from_end;
	if (first < end)
		memcpy(to + (first - start), from + (first - from_start), (size_t) (end - first));
}

static size_t image_write(struct bmdos_disk *d, int64_t offset, const void *data, size_t size)
{
	double start = host_time(), took;
	size_t n = 0;
	d->at = -1;
	if (fseeko(d->f, (off_t) offset, SEEK_SET) == 0)
		n = fwrite(data, 1, size, d->f);
	if (n != size || fflush(d->f) != 0) {
		LOG("writing %u bytes at %lld of a disk image failed: %s\n", (unsigned) size,
		    (long long) offset, strerror(errno));
		clearerr(d->f);
		if (n == size)
			n = 0;
		forget(d, 0); /* the windows have what the image hasn't */
	}
	took = host_time() - start;
	pieces++;
	waited += took;
	if (took > longest)
		longest = took;
	return n;
}

void bmdos_disk_flush(void)
{
	while (count > 0) {
		int i, first = -1;
		for (i = 0; i < RUNS; i++)
			if (runs[i].length > 0 &&
			    (first < 0 || (int) (runs[i].last - runs[first].last) < 0))
				first = i;
		image_write(pending, runs[first].start, runs[first].data, runs[first].length);
		runs[first].length = 0;
		count--;
	}
	pending = NULL;
}

void bmdos_disk_tick(void)
{
	if (count > 0 && host_time() - since >= WRITE_DELAY)
		bmdos_disk_flush();
}

static int overlaps(const struct run *r, int64_t offset, size_t size)
{
	return r->length > 0 && offset < r->start + (int64_t) r->length &&
	       r->start < offset + (int64_t) size;
}

/* The run that SIZE bytes at OFFSET go on from, or are in, and fit in; or
   an empty one if they touch none. NULL if there is neither. */
static struct run *run_for(int64_t offset, size_t size)
{
	struct run *in = NULL, *empty = NULL;
	int i;
	for (i = 0; i < RUNS; i++) {
		struct run *r = &runs[i];
		if (r->length == 0)
			empty = r;
		else if (offset >= r->start && offset <= r->start + (int64_t) r->length &&
		         offset + (int64_t) size <= r->start + WRITE_SIZE &&
		         (in == NULL || overlaps(r, offset, size)))
			in = r;
	}
	for (i = 0; i < RUNS; i++)
		if (&runs[i] != in && overlaps(&runs[i], offset, size))
			return NULL;
	return in != NULL ? in : empty;
}

size_t bmdos_disk_write(struct bmdos_disk *d, int64_t offset, const void *data, size_t size)
{
	static unsigned clock;
	struct run *r;
	int i;
	if (size == 0 || offset < 0)
		return 0;
	written++;
	bytes += size;
	/* The other images' windows go, in case one is this file opened twice. */
	forget(d, 1);
	for (i = 0; i < WINDOWS; i++)
		if (windows[i].d == d)
			lay_over(windows[i].data, windows[i].start, windows[i].length, data, offset, size);
	if (size > WRITE_SIZE) {
		bmdos_disk_flush();
		return image_write(d, offset, data, size);
	}
	if (pending != d || (r = run_for(offset, size)) == NULL) {
		bmdos_disk_flush();
		pending = d;
		r = &runs[0];
	}
	if (count == 0)
		since = host_time();
	if (r->length == 0) {
		r->start = offset;
		count++;
	}
	r->last = ++clock;
	memcpy(r->data + (offset - r->start), data, size);
	if (offset + (int64_t) size > r->start + (int64_t) r->length)
		r->length = (size_t) (offset + (int64_t) size - r->start);
	if (r->length == WRITE_SIZE)
		bmdos_disk_flush();
	return size;
}

static size_t image_read(struct bmdos_disk *d, int64_t offset, void *data, size_t size)
{
	double start = host_time(), took;
	size_t n;
	if (d->at != offset && fseeko(d->f, (off_t) offset, SEEK_SET) != 0) {
		d->at = -1;
		return 0;
	}
	n = fread(data, 1, size, d->f);
	d->at = offset + (int64_t) n;
	if (n != size) {
		/* The end, or an error: neither may stop the next read. */
		clearerr(d->f);
		d->at = -1;
	}
	took = host_time() - start;
	fetches++;
	fetched_bytes += n;
	read_waited += took;
	if (took > read_longest)
		read_longest = took;
	return n;
}

/* The window with the byte at OFFSET, read now if none has it; NULL at the
   image's end. */
static struct window *window_for(struct bmdos_disk *d, int64_t offset)
{
	static unsigned clock;
	struct window *w = NULL;
	size_t size = READ_FIRST;
	int i;
	for (i = 0; i < WINDOWS; i++) {
		struct window *v = &windows[i];
		int64_t end = v->start + (int64_t) v->length;
		if (v->d != d || offset < v->start || offset > end)
			continue;
		if (offset < end) {
			v->last = ++clock;
			return v;
		}
		w = v;
	}
	if (w != NULL) {
		size = w->asked * 2 > READ_SIZE ? READ_SIZE : w->asked * 2;
	} else {
		for (i = 0; i < WINDOWS; i++)
			if (w == NULL || (w->d != NULL && (windows[i].d == NULL ||
			                  (int) (windows[i].last - w->last) < 0)))
				w = &windows[i];
	}
	w->d = NULL;
	w->start = offset;
	w->asked = size;
	w->length = image_read(d, offset, w->data, size);
	if (w->length == 0)
		return NULL;
	for (i = 0; pending == d && i < RUNS; i++)
		if (runs[i].length > 0)
			lay_over(w->data, w->start, w->length,
			         runs[i].data, runs[i].start, runs[i].length);
	w->d = d;
	w->last = ++clock;
	return w;
}

size_t bmdos_disk_read(struct bmdos_disk *d, int64_t offset, void *data, size_t size)
{
	size_t n = 0;
	int i;
	if (size == 0 || offset < 0)
		return 0;
	reads++;
	read_bytes += size;
	for (i = 0; pending == d && i < RUNS; i++) {
		const struct run *r = &runs[i];
		if (!overlaps(r, offset, size))
			continue;
		if (offset >= r->start &&
		    offset + (int64_t) size <= r->start + (int64_t) r->length) {
			memcpy(data, r->data + (offset - r->start), size);
			return size;
		}
		bmdos_disk_flush();
	}
	if (size >= READ_SIZE)
		return image_read(d, offset, data, size);
	while (n < size) {
		const struct window *w = window_for(d, offset + (int64_t) n);
		size_t in, some;
		if (w == NULL)
			break;
		in = (size_t) (offset + (int64_t) n - w->start);
		some = w->length - in < size - n ? w->length - in : size - n;
		memcpy((uint8_t *) data + n, w->data + in, some);
		n += some;
	}
	return n;
}

int64_t bmdos_disk_size(struct bmdos_disk *d)
{
	if (pending == d)
		bmdos_disk_flush();
	d->at = -1;
	if (fseeko(d->f, 0, SEEK_END) != 0)
		return 0;
	return (int64_t) ftello(d->f);
}

struct bmdos_disk *bmdos_disk_open(FILE *f)
{
	struct bmdos_disk *d = malloc(sizeof *d);
	if (d != NULL) {
		d->f = f;
		d->at = -1;
	}
	return d;
}

void bmdos_disk_close(struct bmdos_disk *d)
{
	if (d == NULL)
		return;
	if (pending == d)
		bmdos_disk_flush();
	forget(d, 0);
	free(d);
}

void bmdos_disk_report(void)
{
	if (written != 0 || pieces != 0)
		LOG("disk images: %u writes, %llu KB, in %u pieces, %.2f s, longest %.0f ms\n",
		    written, bytes / 1024, pieces, waited, longest * 1000.0);
	if (reads != 0)
		LOG("disk images: %u reads, %llu KB, from %u pieces, %llu KB, %.2f s, longest %.0f ms\n",
		    reads, read_bytes / 1024, fetches, fetched_bytes / 1024,
		    read_waited, read_longest * 1000.0);
	written = pieces = reads = fetches = 0;
	bytes = read_bytes = fetched_bytes = 0;
	waited = longest = read_waited = read_longest = 0.0;
}
