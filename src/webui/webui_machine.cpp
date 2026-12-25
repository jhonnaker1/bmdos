//
// webui_machine.cpp
//
// BMC64 - A bare metal Commodore emulator for Raspberry Pi
// Copyright (C) 2026 aminch <https://github.com/aminch>
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//
// Modified for BMA800XL from BMC64's src/webui/webui_machine.cpp: the
// Atari 800XL's name, settings file and the file types atari800 can start,
// in place of BMC64's machines.
//
// Modified for BMApple2, BMAtariST, BMNeXT and BMDOS.
//
// Modified for BMA800XL: the Atari 800XL's name, settings file and the
// file types atari800 can start, in place of BMC64's machines.
// Changed for BMCoco, BMApple2, BMAtariST and BMNeXT, and for BMDOS: DOS
// programs and disks.
//

#include "webui.h"

#if BMC64_WEBUI

#include "webui_machine.h"

#include <stdio.h>

// The machine running (src/port/platform.c).
extern "C" const char *bmdos_machine_text(void);
// What goes in its drives (src/port/media.c).
extern "C" const char *const bmdos_floppy_exts[];
extern "C" const char *const bmdos_cd_exts[];

namespace {

// What DOSBox Pure can start (emu_autostart_interrupt() in
// src/port/platform.c loads it as the PC's content and starts the PC
// again): a game's ZIP or folder's program, a DOS program, a CD or floppy
// or hard disk image.
const char *const kRunTypes[] = {
    "zip", "dosz", "exe", "com", "bat", "iso", "cue", "chd", "img", "ima",
    "vhd", "jrc", "tc", "m3u", "conf", 0,
};

const WebUiMachine kMachine = {
    "/bmdos.cfg", kRunTypes,
};

char Lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char) (c - 'A' + 'a') : c;
}

}  // namespace

const WebUiMachine *WebUiMachineGet(void) {
  return &kMachine;
}

const char *WebUiMachineName(void) {
  return bmdos_machine_text();
}

boolean WebUiMachineCanRun(const char *ext) {
  for (const char *const *type = kMachine.run_types; *type != 0; type++) {
    const char *a = ext;
    const char *b = *type;
    while (*a != '\0' && Lower(*a) == *b) {
      a++;
      b++;
    }
    if (*a == '\0' && *b == '\0') return TRUE;
  }
  return FALSE;
}

// The names of TYPES as a JSON list's contents.
static boolean TypesJson(const char *const *types, char *out, unsigned size) {
  unsigned used = 0;
  out[0] = '\0';
  for (; *types != 0; types++) {
    int n = snprintf(out + used, size - used, "%s\"%s\"",
                     used == 0 ? "" : ",", *types);
    if (n < 0 || (unsigned) n >= size - used) return FALSE;
    used += (unsigned) n;
  }
  return TRUE;
}

int WebUiMachineCapsJson(char *out, unsigned size) {
  char run[128], floppy[64], cd[64];
  if (!TypesJson(kMachine.run_types, run, sizeof(run)) ||
      !TypesJson(bmdos_floppy_exts, floppy, sizeof(floppy)) ||
      !TypesJson(bmdos_cd_exts, cd, sizeof(cd))) {
    return -1;
  }

  int length = snprintf(out, size,
                        "{\"settings\":\"%s\",\"run\":[%s],"
                        "\"disk\":{\"floppy\":[%s],\"cd\":[%s]}}",
                        kMachine.settings, run, floppy, cd);
  if (length < 0 || (unsigned) length >= size) return -1;
  return length;
}

#endif  // BMC64_WEBUI
