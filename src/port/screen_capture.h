/*
 * screen_capture.h - PNG captures of the PC's screen (screen_capture.c).
 *
 * The request functions for the web UI are from BMA800XL's
 * screen_capture_request.h, through BMNeXT, BMAmiga and BMTRS80.
 *
 * This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
 * Raspberry Pi. See LICENSE for licensing details.
 */

#ifndef BMDOS_SCREEN_CAPTURE_H_
#define BMDOS_SCREEN_CAPTURE_H_

#include <stddef.h>

/* "000001-doom.png", with the content's name. */
#define BMDOS_CAPTURE_NUMBER_WIDTH 6
#define BMDOS_CAPTURE_NUMBER_MAX 999999U
#define BMDOS_CAPTURE_LABEL_MAX 40
#define BMDOS_CAPTURE_FILENAME_MAX \
	(BMDOS_CAPTURE_NUMBER_WIDTH + 1 + BMDOS_CAPTURE_LABEL_MAX + 4)

#ifdef __cplusplus
extern "C" {
#endif

/* The key (Shift+F12): a capture of the next picture. */
void bmdos_capture_key(void);

/* A picture from the core (platform.c's core_video()), 0x00RRGGBB pixels,
   PITCH bytes a line: kept, if a capture was asked for. */
void bmdos_capture_picture(const void *data, unsigned w, unsigned h, size_t pitch);
/* Called between frames: saves the picture kept, if there is one (TRUE: it
   took a while). */
int bmdos_do_captures(void);
/* While a menu waits: the web UI is told that there is no picture. */
void bmdos_refuse_captures(void);

/* For the web UI. Only the caller whose request was accepted (not 0) may
   collect its result; with TIMEOUT it gives up. */
enum bmdos_capture_result {
	BMDOS_CAPTURE_PENDING, BMDOS_CAPTURE_SAVED,
	BMDOS_CAPTURE_FAILED, BMDOS_CAPTURE_TIMED_OUT
};
int bmdos_request_screen_capture(void);
enum bmdos_capture_result
bmdos_screen_capture_result(char name[BMDOS_CAPTURE_FILENAME_MAX], int timeout);

#ifdef __cplusplus
}
#endif

#endif /* BMDOS_SCREEN_CAPTURE_H_ */
