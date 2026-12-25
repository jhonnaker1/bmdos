/*
 * test.c - src/port/diskwrites.c against images read and written directly: the same
 * data read, and the same images at the end, whatever the order of the
 * reads and writes. After BMNeXT's tools/hostsim/disk_test.c.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#include "../../src/port/diskwrites.c"

static double now;
double host_time(void) { return now; }

static int failed;
static void check(int ok, const char *what)
{
	printf("%s  diskwrites: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failed++;
}

#define IMAGE (1024 * 1024)
static uint8_t model[2][IMAGE], disk[IMAGE], block[80 * 1024], got[80 * 1024];

/* What is in the image, seen by another reader: what would be on the card. */
static int same(int i)
{
	char name[20];
	FILE *f;
	size_t n;
	snprintf(name, sizeof name, "image%d", i);
	f = fopen(name, "rb");
	if (f == NULL)
		return 0;
	n = fread(disk, 1, IMAGE, f);
	fclose(f);
	return n == IMAGE && memcmp(disk, model[i], IMAGE) == 0;
}

static void put(struct bmdos_disk *d, int i, int64_t offset, size_t size)
{
	size_t k;
	for (k = 0; k < size; k++)
		block[k] = (uint8_t) rand();
	if (bmdos_disk_write(d, offset, block, size) != size)
		check(0, "a write");
	memcpy(model[i] + offset, block, size);
}

static int get(struct bmdos_disk *d, int i, int64_t offset, size_t size)
{
	return bmdos_disk_read(d, offset, got, size) == size && memcmp(got, model[i] + offset, size) == 0;
}

int main(void)
{
	FILE *f[2];
	struct bmdos_disk *d[2];
	int i, k, ok = 1, ordered = 1;
	int64_t at;

	srand(1);
	for (i = 0; i < 2; i++) {
		char name[20];
		snprintf(name, sizeof name, "image%d", i);
		for (at = 0; at < IMAGE; at++)
			model[i][at] = (uint8_t) rand();
		f[i] = fopen(name, "w+b");
		if (f[i] == NULL || fwrite(model[i], 1, IMAGE, f[i]) != IMAGE || fflush(f[i]) != 0)
			return 1;
		d[i] = bmdos_disk_open(f[i]);
	}

	for (at = 0; at < 65536; at += 512)
		put(d[0], 0, 4096 + at, 512);
	check(written == 128 && pieces == 1 && same(0), "128 sectors in a row are one write");

	put(d[0], 0, 200 * 512, 512);
	bmdos_disk_tick();
	check(!same(0), "a write waits for more");
	check(get(d[0], 0, 200 * 512, 512) && pieces == 1, "is read back meanwhile");
	check(get(d[0], 0, 199 * 512, 1536) && same(0), "with what is around it too, from the image");
	put(d[0], 0, 300 * 512, 512);
	now += 0.05;
	put(d[0], 0, 301 * 512, 512);
	now += 0.06;
	bmdos_disk_tick();
	check(same(0), "and waits no longer than a tenth of a second");

	/* A sector read (and the next one with it, by stdio), then written. */
	ok = get(d[0], 0, 600 * 512, 512);
	put(d[0], 0, 601 * 512, 512);
	ok = ok && get(d[0], 0, 601 * 512, 512);
	bmdos_disk_flush();
	check(ok && get(d[0], 0, 601 * 512, 512), "nothing old is read after a write");

	/* A file as DOSBox's DOS writes it: a sector, then the two FATs' and
	   the directory's, again and again. */
	bmdos_disk_flush();
	pieces = 0;
	for (k = 0; k < 100; k++) {
		put(d[0], 0, (700 + k) * 512, 512);
		put(d[0], 0, 1 * 512, 512);
		put(d[0], 0, 10 * 512, 512);
		ok = ok && get(d[0], 0, 1 * 512, 512);
		put(d[0], 0, 19 * 512, 512);
	}
	check(ok && pieces == 0, "a file's sectors and its FATs' wait side by side");
	bmdos_disk_flush();
	check(pieces == 4 && same(0), "and are four writes");

	put(d[0], 0, 400 * 512, 512);
	put(d[1], 1, 500 * 512, 512);
	check(same(0) && !same(1), "another image's writes come after");
	put(d[1], 1, 502 * 512, 512);
	put(d[1], 1, 501 * 512, 1024);
	check(get(d[1], 1, 500 * 512, 2048), "a write over two that wait");

	check(bmdos_disk_size(d[1]) == IMAGE && same(1), "the image's size, with what waited in it");
	check(get(d[0], 0, IMAGE - 512, 512), "the last sector");
	check(bmdos_disk_read(d[0], IMAGE, got, 512) == 0 && get(d[0], 0, 0, 512), "nothing past the end");

	{
		FILE *ro = fopen("image1", "rb");
		struct bmdos_disk *r = bmdos_disk_open(ro);
		unsigned before = pieces;
		bmdos_disk_write(r, 0, block, 512);
		bmdos_disk_flush();
		bmdos_disk_flush();
		check(pieces == before + 1 && same(1), "a write that fails is tried once");
		bmdos_disk_close(r);
		fclose(ro);
	}

	/* Reads ahead: 4 KB, then 8, 16, 32 and 32, for a run of sectors. */
	bmdos_disk_flush();
	forget(NULL, 1);
	fetches = 0;
	for (ok = 1, k = 0; k < 184; k++)
		ok = ok && get(d[0], 0, (1000 + k) * 512, 512);
	check(ok && fetches == 5, "184 sectors in a row are five reads");
	for (k = 0; k < 40; k++) {
		ok = ok && get(d[0], 0, (100 + k) * 512, 512);
		ok = ok && get(d[0], 0, (1500 + k) * 512, 512);
	}
	check(ok && fetches == 11, "two runs side by side are read ahead each");
	put(d[0], 0, 130 * 512, 512);
	check(get(d[0], 0, 130 * 512, 512) && get(d[0], 0, 129 * 512, 1536), "a write into what was read ahead");
	put(d[0], 0, 1800 * 512, 512);
	fetches = 0;
	check(get(d[0], 0, 1799 * 512, 512) && fetches == 1 && !same(0), "read ahead over a write that waits");
	bmdos_disk_flush();
	check(get(d[0], 0, 1800 * 512, 512) && fetches == 1 && same(0), "has it once it is written");
	{
		/* The same file opened twice: a write through one is seen by the other. */
		FILE *again = fopen("image0", "r+b");
		struct bmdos_disk *r = bmdos_disk_open(again);
		ok = bmdos_disk_read(r, 1000 * 512, got, 512) == 512;
		put(d[0], 0, 1001 * 512, 512);
		bmdos_disk_flush();
		check(ok && get(r, 0, 1001 * 512, 512), "an image opened twice");
		bmdos_disk_close(r);
		fclose(again);
	}
	{
		/* A write that fails isn't left in what was read ahead. */
		FILE *ro = fopen("image1", "rb");
		struct bmdos_disk *r = bmdos_disk_open(ro);
		ok = get(r, 1, 0, 512);
		memset(block, 0x5a, 512);
		bmdos_disk_write(r, 512, block, 512);
		bmdos_disk_flush();
		check(ok && get(r, 1, 512, 512), "nor is a failed write read back");
		bmdos_disk_close(r);
		fclose(ro);
	}

	/* An image that grows, as a dynamic disk does. */
	{
		FILE *g = fopen("image2", "w+b");
		struct bmdos_disk *r = bmdos_disk_open(g);
		ok = 1;
		for (k = 0; k < 400; k++) {
			for (at = 0; at < 512; at++)
				block[at] = (uint8_t) (k + at);
			ok = ok && bmdos_disk_write(r, (int64_t) k * 512, block, 512) == 512;
			if (k % 7 == 0)
				bmdos_disk_flush();
			ok = ok && bmdos_disk_read(r, (int64_t) k * 512, got, 1024) == 512 && memcmp(got, block, 512) == 0;
			if (k > 0)
				ok = ok && bmdos_disk_read(r, (int64_t) (k - 1) * 512, got, 1024) == 1024 &&
				     got[0] == (uint8_t) (k - 1) && got[512] == (uint8_t) k;
		}
		check(ok, "an image that grows is read to its new end");
		bmdos_disk_close(r);
		fclose(g);
	}

	/* Anything, anywhere, on two disks at once. */
	ok = 1;
	for (k = 0; k < 200000 && ok; k++) {
		static int64_t next[2];
		size_t size = rand() % 50 == 0 ? 1 + rand() % (int) sizeof block :
		              rand() % 20 == 0 ? 516 : 512 * (1 + rand() % 3);
		i = rand() % 8 == 0;
		at = rand() % 4 ? next[i] : rand() % 2 ? next[i] - next[i] % 8192 : rand() % 2 ? (int64_t) (rand() % 40) * 512 : (int64_t) (rand() % 2048) * 512;
		if (at + (int64_t) size > IMAGE)
			at = IMAGE - (int64_t) size;
		next[i] = at + (int64_t) size;
		if (rand() % 2)
			put(d[i], i, at, size);
		else
			ok = get(d[i], i, at, size);
		now += (rand() % 100) / 10000.0;
		bmdos_disk_tick();
		if (k % 5000 == 0) {
			bmdos_disk_flush();
			ordered = ordered && same(0) && same(1);
		}
	}
	check(ok, "200000 reads and writes: all read as written");
	bmdos_disk_flush();
	check(ordered && same(0) && same(1), "and the images the same, byte for byte");

	put(d[0], 0, 512, 512);
	bmdos_disk_close(d[0]);
	check(same(0), "closing an image writes what waits");
	bmdos_disk_close(d[1]);
	fclose(f[0]);
	fclose(f[1]);
	return failed != 0;
}
