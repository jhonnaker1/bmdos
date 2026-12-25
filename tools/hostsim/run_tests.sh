#!/bin/bash
#
# Runs the emulator port on the PC (see host_sim.c) through a set of
# scripted tests and checks the results.
#
#   tools/hostsim/run_tests.sh
#   BMDOS_GAME=game.zip tools/hostsim/run_tests.sh   (also starts a game)
#
# No DOS or game files are needed: DOSBox Pure has its own DOS, and the
# tests' programs are made by dos/make_test_zip.py (BEEP.COM sounds the PC
# speaker until a key is pressed, JOY.COM waits for the joystick's
# button). BMDOS_GAME, if set, is a game's ZIP that is started too, and
# its screen saved (out/game/shot.ppm). Output, including screenshots
# (.ppm), goes to tools/hostsim/out/.
#

set -u

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$HERE/out
SIM=$HERE/build/bmdos_sim

make -s -C "$HERE" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)" || exit 1

rm -rf "$OUT"
mkdir -p "$OUT/zips"
python3 "$HERE/dos/make_test_zip.py" "$OUT/zips/bmdostest.zip" "$OUT/zips/irqtest.zip" || exit 1

FAILED=0
pass() { echo "PASS  $1"; }
fail() { echo "FAIL  $1: $2"; FAILED=$((FAILED + 1)); }

# run NAME CMDLINE SCRIPT: runs the simulator in out/NAME, a stand-in SD
# card with the test ZIP in its dos folder. At most two minutes.
run() {
    local name=$1 cmdline=$2 script=$3
    mkdir -p "$OUT/$name/dos"
    cp "$OUT/zips/bmdostest.zip" "$OUT/$name/dos/"
    (cd "$OUT/$name" && printf "$script" | BMDOS_CMDLINE="root=${ROOT:-.} $cmdline" "$SIM" > log.txt 2>&1 &
     pid=$!; (sleep 120; kill $pid) > /dev/null 2>&1 & killer=$!; wait $pid; kill $killer 2>/dev/null)
}

# check_log NAME REGEX MESSAGE: the log must contain REGEX
check_log() {
    if grep -Eq "$2" "$OUT/$1/log.txt"; then
        pass "$1: $3"
    else
        fail "$1" "$3 (see out/$1/log.txt)"
    fi
}

# check_no_log NAME REGEX MESSAGE: the log must not contain REGEX
check_no_log() {
    if grep -Eq "$2" "$OUT/$1/log.txt"; then
        fail "$1" "$3 (see out/$1/log.txt)"
    else
        pass "$1: $3"
    fi
}

# check_cfg NAME REGEX MESSAGE: out/NAME/bmdos.cfg must have a line REGEX
check_cfg() {
    if grep -Eq "$2" "$OUT/$1/bmdos.cfg" 2>/dev/null; then
        pass "$1: $3"
    else
        fail "$1" "$3 (not in out/$1/bmdos.cfg)"
    fi
}

# count NAME FILE R G B: how many pixels of that colour the screenshot has
count() {
    python3 - "$OUT/$1/$2.ppm" "$3" "$4" "$5" <<'EOF'
import sys
try:
    data = open(sys.argv[1], 'rb').read()
except OSError:
    print(0)
    sys.exit(0)
parts = data.split(b'\n', 3)
px = parts[3]
want = bytes(int(v) for v in sys.argv[2:5])
print(sum(1 for i in range(0, len(px), 3) if px[i:i + 3] == want))
EOF
}

differ() {
    if [ -f "$OUT/$1/$2.ppm" ] && [ -f "$OUT/$1/$3.ppm" ] && ! cmp -s "$OUT/$1/$2.ppm" "$OUT/$1/$3.ppm"; then
        pass "$1: $2 and $3 differ"
    else
        fail "$1" "$2 and $3 should differ"
    fi
}

# sound NAME N: the Nth "audio" line's frames of tone (sound that swings:
# not silence, nor the level a PC speaker is left at once it stops)
sound() {
    grep "audio written" "$OUT/$1/log.txt" | sed -n "${2}p" | sed 's/.*tone \([0-9]*\) frames.*/\1/'
}

# USB HID usages used below.
F12=0x45 UP=0x52 DOWN=0x51 ENTER=0x28 SPACE=0x2c POWER=0x66
# KEY USAGE FRAME: press at FRAME, release two frames later
key() { printf '%d key %s 1\\n%d key %s 0\\n' "$2" "$1" $(($2 + 2)) "$1"; }

# downs N FRAME: N presses of Down from FRAME, five frames apart
downs() {
    local i
    for ((i = 0; i < $1; i++)); do key $DOWN $(($2 + i * 5)); done
}

# check_file NAME FILE REGEX MESSAGE: out/NAME/FILE must have a line REGEX
check_file() {
    if grep -Eq "$3" "$OUT/$1/$2" 2>/dev/null; then
        pass "$1: $4"
    else
        fail "$1" "$4 (not in out/$1/$2)"
    fi
}
# not_in_file NAME FILE REGEX MESSAGE: the opposite
not_in_file() {
    if grep -Eq "$3" "$OUT/$1/$2" 2>/dev/null; then
        fail "$1" "$4 (it is in out/$1/$2)"
    else
        pass "$1: $4"
    fi
}

ZIP=./dos/bmdostest.zip
# HOST_PAD_* bits (src/host.h)
PAD_A=1 PAD_DOWN=0x2000

echo "No content: DOSBox Pure's start menu, then its command line"
run boot "" "250 shot menu.ppm\n$(key $ENTER 260)400 shot prompt.ppm\n401 quit\n"
check_log boot "starting with no content" "starts with nothing to run"
check_log boot "DOSBox Pure running: 640x400, 70.09 Hz" "DOSBox Pure runs (VGA's 70 Hz text mode)"
check_log boot "Program: PUREMENU" "its start menu"
check_log boot "Program: DOSBOX" "Enter: its command line"
check_log boot "THROTTLE.*VSYNC 60" "told it's paced by a 60 Hz display"
differ boot menu prompt
check_no_log boot "audio underrun \\(" "no sound underruns"
if [ -d "$OUT/boot/dos/system" ] && [ -d "$OUT/boot/dos/saves" ]; then
    pass "boot: dos/system and dos/saves made on the card"
else
    fail "boot" "no dos/system or dos/saves on the card"
fi

echo "A ZIP: its programs, the keyboard at the DOS prompt, the PC speaker"
# The start menu lists BEEP.COM, JOY.COM, SERIAL.COM, then "Go to Command
# Line".
run zip "content=$ZIP" "$(key $DOWN 200)$(key $DOWN 205)$(key $DOWN 207)$(key $ENTER 210)300 type BEEP\n$(key $ENTER 330)380 audio\n420 audio\n$(key $SPACE 430)480 audio\n520 audio\n530 quit\n"
check_log zip "starting \./dos/bmdostest\.zip" "the ZIP is the PC's content"
check_log zip "Program: BEEP" "BEEP typed at the prompt runs BEEP.COM"
before=$(sound zip 1) during=$(sound zip 2) after1=$(sound zip 3) after2=$(sound zip 4)
if [ -n "$during" ] && [ $((during - before)) -ge 20000 ]; then
    pass "zip: the speaker sounds ($((during - before)) frames of tone in 40)"
else
    fail "zip" "no speaker sound (${before:-?} to ${during:-?})"
fi
if [ -n "$after2" ] && [ "$after2" -eq "$after1" ]; then
    pass "zip: a key stops it"
else
    fail "zip" "the sound went on after the key (${after1:-?} to ${after2:-?})"
fi

echo "A gamepad: as keys (DOSBox Pure's mapper), and as the PC's joystick"
# Auto: an unknown program's gamepad is the keyboard (D-pad arrows, A
# Enter): it chooses JOY.COM in the start menu.
run padkeys "content=$ZIP" "200 pad 0 $PAD_DOWN\n206 pad 0 0\n220 pad 0 $PAD_A\n226 pad 0 0\n300 quit\n"
check_log padkeys "Program: JOY" "the D-pad and A chose and ran JOY.COM"
# PC Joystick 1: A is the joystick's first button, which JOY.COM waits for.
run joystick "content=$ZIP pad1_type=joystick1" "$(key $DOWN 200)$(key $ENTER 210)380 shot waiting.ppm\n400 pad 0 $PAD_A\n440 pad 0 0\n460 shot pressed.ppm\n461 quit\n"
check_log joystick "Program: JOY" "JOY.COM runs"
if [ "$(grep -c "Program: DOSBOX" "$OUT/joystick/log.txt")" -ge 2 ]; then
    pass "joystick: the button ended JOY.COM"
else
    fail "joystick" "JOY.COM never saw the button"
fi
differ joystick waiting pressed

echo "The menu: settings saved in bmdos.cfg"
# Gamepads (the seventh item), Gamepad 1, PC Joystick 1 (the third type).
run padmenu "content=$ZIP" "$(key $F12 200)$(downs 6 205)$(key $ENTER 235)$(key $ENTER 242)$(key $DOWN 250)$(key $DOWN 255)$(key $ENTER 260)300 quit\n"
check_cfg padmenu "^pad1_type=joystick1" "Gamepads > Gamepad 1 > PC Joystick 1"
# DOSBox Settings (the sixth item), its first category, its first
# setting, the next value.
run coremenu "content=$ZIP" "$(key $F12 200)230 shot menu.ppm\n$(downs 5 235)$(key $ENTER 262)290 shot settings.ppm\n$(key $ENTER 300)$(key $ENTER 310)$(key $DOWN 320)$(key $ENTER 330)$(key $F12 340)400 quit\n"
check_cfg coremenu "^dosbox_pure_[a-z0-9_]+=" "a DOSBox Pure setting changed in the menu"
check_log coremenu "DOSBox Pure settings in [0-9]+ categories" "the core's settings were listed"
differ coremenu menu settings
n=$(count coremenu menu 0 0 172)
if [ "$n" -gt 100000 ]; then
    pass "coremenu: the menu is on the screen, blue ($n pixels)"
else
    fail "coremenu" "the menu isn't on the screen ($n blue pixels)"
fi
# DOSBox Pure's Menu and Keyboard (the fourth item): its on-screen menu
# over the DOS prompt.
run coremenu2 "" "$(key $ENTER 200)290 shot before.ppm\n$(key $F12 300)$(key $DOWN 310)$(key $DOWN 315)$(key $DOWN 320)$(key $ENTER 330)400 shot after.ppm\n401 quit\n"
differ coremenu2 before after
# Restart the PC (the third item): the core starts again.
# Then the keyboard must still reach DOSBox Pure's start menu: Down and
# Enter choose JOY.COM (DOSBox Pure sets its keyboard callback only once).
run restart "content=$ZIP" "$(key $F12 200)$(key $DOWN 210)$(key $DOWN 215)$(key $ENTER 220)$(key $DOWN 400)$(key $ENTER 410)500 quit\n"
check_log restart "starting the PC again" "Restart the PC"
if [ "$(grep -c "DOSBox Pure running" "$OUT/restart/log.txt")" -ge 2 ]; then
    pass "restart: DOSBox Pure ran again"
else
    fail "restart" "DOSBox Pure didn't start again"
fi
check_log restart "Program: JOY" "the keyboard works after the restart"
# Run Nothing (the second item): DOSBox Pure forgets the ZIP. It took a
# load after an unload for the same content again (its own frontends unload
# the core in between), so the ZIP's start menu came back, and the next
# game's changed files went into the first one's save.
run nothing "content=$ZIP" "$(key $F12 200)$(key $DOWN 210)$(key $ENTER 220)$(key $DOWN 400)$(key $ENTER 410)500 quit\n"
check_log nothing "starting with no content" "Run Nothing"
if sed -n '/starting with no content/,$p' "$OUT/nothing/log.txt" | grep -q "Program: JOY"; then
    fail "nothing" "the ZIP's start menu came back after Run Nothing"
else
    pass "nothing: the ZIP is gone after Run Nothing"
fi

echo "The web UI's Run, and content that isn't there"
run webrun "" "200 run $ZIP\n500 quit\n"
check_log webrun "web UI: starting \./dos/bmdostest\.zip" "the web UI's request"
check_log webrun "starting \./dos/bmdostest\.zip" "the PC starts with it"
check_cfg webrun "^content=\./dos/bmdostest\.zip" "kept as the content to start with"
run missing "content=./dos/nothere.zip" "200 quit\n"
check_log missing "nothere\.zip is not there: starting without it" "says so and starts without it"

echo "Sound at the Pi 4 and 5's HDMI rate (48 kHz)"
mkdir -p "$OUT/rate48"
(cd "$OUT/rate48" && printf '200 quit\n' | BMDOS_SIM_RATE=48000 BMDOS_CMDLINE="root=." "$SIM" > log.txt 2>&1)
check_log rate48 "DOSBox Pure running: .* sound 48000 Hz" "the core makes its sound at 48 kHz"

echo "A display without 32-bit colour (RGB565)"
mkdir -p "$OUT/rgb565"
(cd "$OUT/rgb565" && printf '250 shot menu.ppm\n251 quit\n' | BMDOS_SIM_NO32=1 BMDOS_CMDLINE="root=." "$SIM" > log.txt 2>&1)
if [ -f "$OUT/rgb565/menu.ppm" ] && [ "$(count rgb565 menu 0 0 0)" -lt 200000 ]; then
    pass "rgb565: the start menu drawn in RGB565"
else
    fail "rgb565" "no picture in RGB565"
fi

echo "A USB stick with the content on it, pulled out"
mkdir -p "$OUT/usb/usb"
cp "$OUT/zips/bmdostest.zip" "$OUT/usb/usb/"
(cd "$OUT/usb" && printf '200 usb 1 0\n400 quit\n' | BMDOS_USB=1 \
    BMDOS_CMDLINE="root=. content=usb/bmdostest.zip" "$SIM" > log.txt 2>&1)
check_log usb "starting usb/bmdostest\.zip" "started from the stick"
check_log usb "USB stick 1 out: the PC's content was on it" "the stick pulled out is noticed"
check_log usb "usb/bmdostest\.zip was on the USB stick pulled out: starting without it" "the PC starts again without it"

echo "A disk image on a USB stick (USB:/...)"
# On the Pi a stick's files are "USB:/NAME". DOSBox Pure took a path that
# doesn't start with "/" as relative to the content's folder, so a disk
# image there wasn't found (USB:/USB:/NAME); ZIPs were opened without that
# lookup. src/patches/dosbox_pure_volume_path_patch.diff. A folder called
# "USB:" stands in for the stick, as FatFs's volume does.
mkdir -p "$OUT/usbimage/USB:"
python3 "$HERE/dos/make_test_img.py" "$OUT/zips/bmdostest.zip" BEEP.COM "$OUT/usbimage/USB:/BMDOSTST.IMG" || exit 1
(cd "$OUT/usbimage" && printf "$(key $ENTER 200)300 quit\n" | \
    BMDOS_CMDLINE="root=. content=USB:/BMDOSTST.IMG" "$SIM" > log.txt 2>&1)
check_no_log usbimage "Unable to open" "DOSBox Pure opened the image"
check_log usbimage "Program: BEEP" "BEEP.COM ran from the floppy image (A:)"

# A ZIP with a small .IMG file that is no floppy's size (a game's pictures):
# DOSBox Pure 1.0-preview8 looked past the end of its list of floppies
# (its issue #775) and could freeze or crash. Built on a Mac it passes this
# too, so this only shows that such a ZIP starts, not that the fix works.
mkdir -p "$OUT/smallimg/dos"
python3 - "$OUT/zips/bmdostest.zip" "$OUT/smallimg/dos/smallimg.zip" <<'EOF' || exit 1
import sys, zipfile
beep = zipfile.ZipFile(sys.argv[1]).read("BEEP.COM")
with zipfile.ZipFile(sys.argv[2], "w") as z:
    z.writestr("BEEP.COM", beep)
    z.writestr("PICS.IMG", bytes(1001 * 512))
EOF
(cd "$OUT/smallimg" && printf "$(key $ENTER 200)300 quit\n" | \
    BMDOS_CMDLINE="root=. content=./dos/smallimg.zip" "$SIM" > log.txt 2>&1 &
 pid=$!; (sleep 120; kill -9 $pid) > /dev/null 2>&1 & killer=$!; wait $pid; kill $killer 2>/dev/null)
check_log smallimg "Program: BEEP" "a ZIP with a small .IMG that is no floppy starts"

echo "IRQ 13 to 15 have handlers (DOSBox Pure's BIOS leaves them empty)"
# IRQ.COM, the only program in its ZIP, issues INT 75h, 76h and 77h: with
# the vectors at 0000:0000 the PC would stop there (FreeDOS's UDVD2 did,
# at the CD drive's IRQ 14).
mkdir -p "$OUT/irq/dos"
cp "$OUT/zips/irqtest.zip" "$OUT/irq/dos/"
(cd "$OUT/irq" && printf "$(key $ENTER 200)400 quit\n" | \
    BMDOS_CMDLINE="root=. content=./dos/irqtest.zip" "$SIM" > log.txt 2>&1)
check_log irq "default handlers for IRQ 13, 14 and 15" "BMDOS set their vectors"
check_log irq "Program: IRQ" "IRQ.COM runs"
if [ "$(grep -c "Program: DOSBOX" "$OUT/irq/log.txt")" -ge 1 ] && \
   [ "$(grep -n "Program: IRQ" "$OUT/irq/log.txt" | head -1 | cut -d: -f1)" -lt \
     "$(grep -n "Program: DOSBOX" "$OUT/irq/log.txt" | tail -1 | cut -d: -f1)" ]; then
    pass "irq: INT 75h, 76h and 77h returned, and IRQ.COM ended"
else
    fail "irq" "IRQ.COM never came back (see out/irq/log.txt)"
fi

echo "FujiNet: COM1 to a FujiNet-PC (a stand-in) over TCP"
# fake_fujinet.py listens as FujiNet-PC's BoIP does (BMDOS connects to it),
# and answers each byte with its case flipped; SERIAL.COM sends BMDOS out of COM1 and ends
# once five bytes have come back.
FN_PORT=$((47000 + $$ % 1000))
mkdir -p "$OUT/fujinet/dos"
cp "$OUT/zips/bmdostest.zip" "$OUT/fujinet/dos/"
python3 "$HERE/fake_fujinet.py" $FN_PORT 60 > "$OUT/fujinet/fake.txt" 2>&1 &
fake=$!
sleep 0.5
(cd "$OUT/fujinet" && printf "$(key $DOWN 200)$(key $DOWN 205)$(key $DOWN 210)$(key $ENTER 220)300 type serial\n$(key $ENTER 400)1200 quit\n" | \
    BMDOS_CMDLINE="root=. content=./dos/bmdostest.zip fujinet=1 fujinet_host=127.0.0.1 fujinet_port=$FN_PORT" \
    "$SIM" > log.txt 2>&1)
sleep 1
kill $fake 2>/dev/null
check_log fujinet "FujiNet on COM1" "the FujiNet port is COM1"
check_log fujinet "FujiNet-PC connected \(127\.0\.0\.1:[0-9]+\), on COM1" "connected to FujiNet-PC"
check_log fujinet "Program: SERIAL" "SERIAL.COM runs"
if grep -q "got b'BMDOS'" "$OUT/fujinet/fake.txt"; then
    pass "fujinet: COM1's bytes reached FujiNet-PC"
else
    fail "fujinet" "FujiNet-PC got no BMDOS (see out/fujinet/fake.txt)"
fi
if [ "$(grep -c "Program: DOSBOX" "$OUT/fujinet/log.txt")" -ge 2 ]; then
    pass "fujinet: its answers came back in, and SERIAL.COM ended"
else
    fail "fujinet" "SERIAL.COM never got its five bytes back"
fi

echo "Wi-Fi settings changed in the menu keep the Wi-Fi key (from BMCoco)"
# A key of 64 hex digits (as wpa_passphrase writes it, not in quotes):
# Network (the eleventh item), Wi-Fi Country (four down), GB.
KEY=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
mkdir -p "$OUT/wifikey"
printf 'country=US\n\nnetwork={\n\tssid="Home"\n\tpsk=%s\n\tkey_mgmt=WPA-PSK\n}\n' $KEY > "$OUT/wifikey/wpa_supplicant.conf"
(cd "$OUT/wifikey" && printf "$(key $F12 200)$(downs 10 205)$(key $ENTER 260)$(key $DOWN 270)$(key $DOWN 275)$(key $DOWN 280)$(key $DOWN 285)$(key $ENTER 290)$(key 0x2a 300)$(key 0x2a 305)310 type GB\n$(key $ENTER 330)400 quit\n" | \
    BMDOS_CMDLINE="root=." "$SIM" > log.txt 2>&1)
if grep -q "^country=GB" "$OUT/wifikey/wpa_supplicant.conf"; then
    pass "wifikey: the country changed"
else
    fail "wifikey" "the country didn't change (see out/wifikey/wpa_supplicant.conf)"
fi
if grep -q "psk=$KEY\$" "$OUT/wifikey/wpa_supplicant.conf"; then
    pass "wifikey: the 64 digit key kept as it was"
else
    fail "wifikey" "the key was spoiled (see out/wifikey/wpa_supplicant.conf)"
fi

echo "Screen captures (Shift+F12, and the web UI's)"
# is_capture NAME CAPTURE SHOT...: the PNG in screencaptures/ is the picture of
# one of the screenshots (which have 5, 6 and 5 bits of each colour)
is_capture() {
    local name=$1 capture=$2 shot shots=()
    shift 2
    for shot in "$@"; do shots+=("$OUT/$name/$shot.ppm"); done
    set -- "$name" "$capture"
    if python3 - "$OUT/$1/screencaptures/$2.png" "${shots[@]}" <<'PY'
import struct, sys, zlib
def png(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n'
    at, chunks = 8, {}
    while at < len(d):
        n, kind = struct.unpack('>I4s', d[at:at + 8])
        body = d[at + 8:at + 8 + n]
        assert struct.unpack('>I', d[at + 8 + n:at + 12 + n])[0] == zlib.crc32(kind + body)
        chunks[kind] = body
        at += 12 + n
    assert kind == b'IEND'
    w, h, bits, mode = struct.unpack('>IIBB', chunks[b'IHDR'][:10])
    raw, size = zlib.decompress(chunks[b'IDAT']), {2: 3, 3: 1}[mode]
    assert bits == 8 and len(raw) == h * (w * size + 1)
    out = b''
    for y in range(h):
        line = raw[y * (w * size + 1):(y + 1) * (w * size + 1)]
        assert line[0] == 0
        out += line[1:]
    if mode == 3:
        pal = chunks[b'PLTE']
        out = b''.join(pal[i * 3:i * 3 + 3] for i in out)
    return w, h, out
w, h, picture = png(sys.argv[1])
masks = (0xf8, 0xfc, 0xf8)
def is_shot(path):
    _, size, _, frame = open(path, 'rb').read().split(b'\n', 3)
    top = w * (h * 9 // 10) * 3  # without the last lines, where messages are
    return size == b'%d %d' % (w, h) and len(frame) == len(picture) and all(
        (a ^ b) & masks[i % 3] == 0
        for i, (a, b) in enumerate(zip(picture[:top], frame[:top])))
assert any(is_shot(path) for path in sys.argv[2:])
PY
    then
        pass "$1: $2.png is the PC's picture"
    else
        fail "$1" "$2.png isn't the PC's picture"
    fi
}

mkdir -p "$OUT/capture/screencaptures"
echo other > "$OUT/capture/screencaptures/000007-other.png"
run capture "content=$ZIP" "300 key 0xe1 1\n302 key $F12 1\n302 shot a.ppm\n303 shot b.ppm\n304 shot c.ppm\n304 key $F12 0\n306 key 0xe1 0\n400 capture\n400 capture-result\n400 capture\n420 capture-result\n$(key $F12 430)450 shot menu.ppm\n451 capture\n460 capture-result\n500 quit\n"
check_log capture "screencaptures/000008-bmdostest\.png" "Shift+F12: numbered after the highest there"
check_log capture "capture result: pending" "the web UI waits for the file"
check_log capture "capture: busy" "one web UI request at a time"
check_log capture "capture result: saved 000009-bmdostest\.png" "the web UI gets the name"
check_log capture "capture result: failed" "none while the menu is open"
is_capture capture 000008-bmdostest a b c
if [ "$(cat "$OUT/capture/screencaptures/000007-other.png")" = other ]; then
    pass "capture: files there are left alone"
else
    fail capture "a file there was overwritten"
fi
mkdir -p "$OUT/capturefail"
touch "$OUT/capturefail/screencaptures"
run capturefail "" '200 capture\n200 capture-result timeout\n210 capture\n230 capture-result\n240 quit\n'
check_log capturefail "capture result: timed out" "the web UI can give up"
check_log capturefail "capture result: failed" "and hears of a failure"

# job FRAME JOB...: a web UI request, and its answer ten frames later
job() { printf '%d job %s\\n%d job-result\\n' "$1" "$2" $(($1 + 10)); }

echo "Disks put in and taken out as the PC runs"
DISKS=$OUT/disks
mkdir -p "$DISKS"
python3 "$HERE/dos/make_test_img.py" "$OUT/zips/bmdostest.zip" BEEP.COM "$DISKS/beep.img" || exit 1
python3 "$HERE/dos/make_test_img.py" "$OUT/zips/bmdostest.zip" JOY.COM "$DISKS/joy.img" || exit 1
python3 "$HERE/dos/make_test_iso.py" "$OUT/zips/bmdostest.zip" BEEP.COM "$DISKS/beep.iso" || exit 1
python3 "$HERE/dos/make_test_iso.py" "$OUT/zips/bmdostest.zip" JOY.COM "$DISKS/joy.iso" || exit 1
# with_disks NAME: the disks in out/NAME/dos. The card is "SD:" there, as on
# the Pi: DOSBox Pure takes "./dos/NAME" as relative to the content's folder.
with_disks() { mkdir -p "$OUT/$1/dos"; cp "$DISKS"/* "$OUT/$1/dos/"; ln -s . "$OUT/$1/SD:"; }
ROOT=SD:
# The start menu's "Go to Command Line" is after its three programs.
PROMPT="$(downs 3 200)$(key $ENTER 220)"
with_disks media
: > "$OUT/media/dos/empty.img"
dd if=/dev/zero of="$OUT/media/dos/hard.img" bs=1048576 count=4 2>/dev/null
run media "content=SD:/dos/bmdostest.zip" "$PROMPT$(job 300 media)$(job 320 'insert floppy | SD:/dos/beep.img')$(job 340 'insert cd | SD:/dos/joy.iso')$(job 360 media)380 type A:\n$(key $ENTER 400)420 type BEEP\n$(key $ENTER 450)$(key $SPACE 520)560 type D:\n$(key $ENTER 580)600 type JOY\n$(key $ENTER 630)$(job 700 'insert floppy | SD:/dos/joy.img')$(job 720 media)$(job 740 'eject floppy')$(job 760 'eject floppy')$(job 780 'insert floppy | SD:/dos/hard.img')$(job 800 'insert floppy | SD:/dos/empty.img')$(job 820 'insert floppy | SD:/dos/joy.iso')$(job 840 'insert cd | SD:/dos/none.iso')$(job 860 'insert d9 | SD:/dos/joy.iso')$(job 880 media)900 quit\n"
check_log media '"id":"floppy","name":"Floppy \(A:\)","kind":"floppy","inserted":false.*"id":"cd","name":"CD \(D:\)","kind":"cd","inserted":false' "both drives empty at first"
check_log media '"id":"floppy"[^}]*"inserted":true,"image":"[^"]*beep\.img".*"id":"cd"[^}]*"inserted":true,"image":"[^"]*joy\.iso"' "a floppy in A:, a CD in D:"
check_log media "Program: BEEP" "a program runs from the floppy"
check_log media "Program: JOY" "and one from the CD"
check_log media '"id":"floppy"[^}]*"inserted":true,"image":"[^"]*joy\.img"' "another floppy in its place"
check_log media "job result: 409 There is nothing in it" "an empty drive has nothing to eject"
check_log media "job result: 409 That is a hard disk image" "no hard disk in the floppy drive"
check_log media "job result: 409 The file is empty" "nor an empty file"
check_log media "job result: 409 Not an image for that drive" "nor a CD"
check_log media "job result: 409 The file can't be read" "nor a file that isn't there"
check_log media "job result: 400 There is no such drive" "nor one in a drive that isn't there"
check_file media bmdos.cfg "^cd=SD:/dos/joy\.iso$" "the CD is kept"
check_file media bmdos.cfg "^floppy=$" "the floppy taken out isn't"

# Kept disks are in at the start and after Restart the PC (the menu's third
# item), and out once other content is chosen.
with_disks kept
run kept "content=SD:/dos/bmdostest.zip floppy=SD:/dos/beep.img cd=SD:/dos/joy.iso" "$(job 200 media)$(key $F12 220)$(downs 2 230)$(key $ENTER 245)$(job 400 media)420 run SD:/dos/bmdostest.zip\n$(job 600 media)620 quit\n"
if [ "$(grep -Ec '"image":"[^"]*beep\.img".*"image":"[^"]*joy\.iso"' "$OUT/kept/log.txt")" -eq 2 ]; then
    pass "kept: the disks are in at the start, and after Restart the PC"
else
    fail kept "the disks should be in at the start and after a restart (see out/kept/log.txt)"
fi
if tail -5 "$OUT/kept/log.txt" | grep -q '"id":"floppy"[^}]*"inserted":false.*"id":"cd"[^}]*"inserted":false'; then
    pass "kept: other content starts without them"
else
    fail kept "the disks stayed for other content (see out/kept/log.txt)"
fi

# A CD that is the content is in D: already; another takes its place.
with_disks cdcontent
run cdcontent "content=SD:/dos/beep.iso" "$(job 200 media)$(job 220 'insert cd | SD:/dos/joy.iso')$(job 240 media)$(job 260 'eject cd')$(job 280 media)300 quit\n"
check_log cdcontent '"id":"cd"[^}]*"inserted":true,"image":"[^"]*beep\.iso"' "the CD that was run is in the drive"
check_log cdcontent '"id":"cd","name":"CD \(D:\)"[^}]*"inserted":true,"image":"[^"]*joy\.iso"' "another takes its place in D:"

# A file written on a floppy image: its sectors reach the image in a few
# big writes (src/port/diskwrites.c), and are all there, though the
# simulator is stopped without taking the floppy out.
with_disks diskwrite
cp "$OUT/zips/bmdostest.zip" "$OUT/diskwrite/dos/big.zip"
python3 - "$OUT/diskwrite/dos" <<'EOF' || exit 1
import random, sys, zipfile
random.seed(3)
data = random.randbytes(300000)
open(sys.argv[1] + "/big.bin", "wb").write(data)
with zipfile.ZipFile(sys.argv[1] + "/big.zip", "a") as z:
    z.writestr("BIG.BIN", data)
EOF
run diskwrite "content=SD:/dos/big.zip floppy=SD:/dos/beep.img" "${PROMPT}300 type COPY C:\\\\BIG.BIN A:\n$(key $ENTER 420)900 quit\n"
check_log diskwrite "disk images: [0-9]{3,} writes, [0-9]+ KB, in [0-9]{1,2} pieces" "hundreds of sectors are written in a few pieces"
if python3 - "$OUT/diskwrite/dos" <<'EOF'
import struct, sys
img = open(sys.argv[1] + "/beep.img", "rb").read()
want = open(sys.argv[1] + "/big.bin", "rb").read()
bps, spc, res, fats, roots = struct.unpack_from("<HBHBH", img, 11)
spf = struct.unpack_from("<H", img, 22)[0]
def fat(n, copy):
    o = (res + copy * spf) * bps + n * 3 // 2
    v = img[o] | img[o + 1] << 8
    return v >> 4 if n & 1 else v & 0xFFF
root = (res + fats * spf) * bps
data = root + roots * 32
for e in range(root, data, 32):
    if img[e:e + 11] == b"BIG     BIN":
        c, size = struct.unpack_from("<HL", img, e + 26)
        got = b""
        while 2 <= c < 0xFF0:
            got += img[data + (c - 2) * spc * bps:data + (c - 1) * spc * bps]
            if fat(c, 0) != fat(c, 1):
                sys.exit("the two FATs differ")
            c = fat(c, 0)
        sys.exit(0 if size == len(want) and got[:size] == want else "BIG.BIN isn't what was copied")
sys.exit("no BIG.BIN on the floppy")
EOF
then
    pass "diskwrite: and the file on the image is the one copied"
else
    fail diskwrite "the file on the floppy image is wrong (see out/diskwrite)"
fi

# A disk on a USB stick pulled out is out of the drive.
mkdir -p "$OUT/usbdisk/usb"
cp "$DISKS/beep.img" "$OUT/usbdisk/usb/"
(cd "$OUT/usbdisk" && printf "$(job 200 'insert floppy | usb/beep.img')$(job 220 media)240 usb 1 0\n$(job 400 media)420 quit\n" | BMDOS_USB=1 \
    BMDOS_CMDLINE="root=." "$SIM" > log.txt 2>&1)
check_log usbdisk '"image":"[^"]*beep\.img"' "a floppy from a USB stick"
check_log usbdisk "drive A: is empty: its disk was on the USB stick" "out with the stick"

# Disks (the fifth item), Floppy, Insert, the file browser at the dos folder:
# beep.img is first after "..".
with_disks diskmenu
rm "$OUT/diskmenu/dos/joy.img"
run diskmenu "content=SD:/dos/bmdostest.zip" "$(key $F12 200)$(downs 4 210)$(key $ENTER 235)$(key $ENTER 245)255 shot drive.ppm\n$(key $ENTER 260)275 shot browse.ppm\n280 type b\n$(key $ENTER 290)300 shot after.ppm\n$(key $F12 310)$(job 330 media)350 quit\n"
check_log diskmenu "drive A:" "Disks > Floppy > Insert"
check_cfg diskmenu "^floppy=SD:/dos/beep\.img" "kept in bmdos.cfg"

echo "Profiles"
with_disks profile
mkdir -p "$OUT/profile/dos"
printf 'mouse_speed=150\nvolume=80\ndosbox_pure_memory_size=32\n' > "$OUT/profile/bmdos.cfg"
run profile "" "200 run SD:/dos/bmdostest.zip\n$(job 400 'insert floppy | SD:/dos/beep.img')$(job 420 'create Work 3.1!')$(job 440 profiles)$(job 460 'delete work-3-1')$(job 480 'rename work-3-1 | My \"DOS\"')$(job 500 'rename main | Other')$(job 520 'switch work-3-1')$(job 540 'switch nothere')$(job 560 profiles)$(job 580 'eject floppy')$(job 600 'switch main')700 quit\n"
check_log profile '"running":"work-3-1".*"id":"main","name":"Main","content":"bmdostest\.zip".*"32 MB".*"drive":"A:","image":"beep\.img".*"name":"Work 3\.1!"' "a new profile runs, and is listed with Main"
check_log profile '"name":"My \\"DOS\\""' "renamed"
check_log profile "job result: 409 The running profile can't be deleted" "the running one can't be deleted"
check_log profile "job result: 409 Main keeps its name" "nor Main renamed"
check_log profile "job result: 409 There is no such profile" "one that isn't there"
check_log profile "is already running" "nor the running one switched to"
check_log profile "job result: 202" "a switch is answered"
check_log profile "reboot requested" "and reboots"
check_file profile bmdos.cfg "^volume=80" "the shared settings stay where they were"
check_file profile bmdos.cfg "^floppy=SD:/dos/beep\.img" "Main keeps its floppy when the other's is taken out"
check_file profile profiles/active.txt "^profile=main$" "the one to start with"
check_file profile profiles/work-3-1/bmdos.cfg "^content=SD:/dos/bmdostest\.zip" "it starts as a copy of the running one"
check_file profile profiles/work-3-1/bmdos.cfg "^mouse_speed=150" "with the settings a profile has of its own"
check_file profile profiles/work-3-1/bmdos.cfg "^dosbox_pure_memory_size=32" "and DOSBox Pure's"
check_file profile profiles/work-3-1/bmdos.cfg "^floppy=$" "and its own disks"
not_in_file profile profiles/work-3-1/bmdos.cfg "volume" "without the shared ones"
# The next boots: the other profile, then one that can't be read.
echo "profile=work-3-1" > "$OUT/profile/profiles/active.txt"
printf 'content=SD:/dos/irqtest.zip\ncd=SD:/dos/joy.iso\ndosbox_pure_memory_size=8\n' > "$OUT/profile/profiles/work-3-1/bmdos.cfg"
cp "$OUT/zips/irqtest.zip" "$OUT/profile/dos/"
run profile "" "$(job 200 'delete work-3-1')$(job 220 media)250 quit\n"
check_log profile 'profile My "DOS"' "it starts at the next boot"
check_log profile "starting SD:/dos/irqtest\.zip" "with its own content"
check_log profile '"id":"cd"[^}]*"inserted":true,"image":"[^"]*joy\.iso"' "and its own disks"
echo "profile=gone" > "$OUT/profile/profiles/active.txt"
run profile "" "$(job 200 profiles)$(job 220 'delete work-3-1')$(job 240 profiles)260 quit\n"
check_log profile "Profile gone can't be read: started Main" "one that can't be read: Main"
check_log profile '"running":"main","message":"Profile gone' "and the web UI says so"
if [ -e "$OUT/profile/profiles/work-3-1" ]; then
    fail profile "the deleted profile is still there"
else
    pass "profile: one deleted, with its folder"
fi
# Profiles (the eighth item), New (one down), a name.
ROOT=.
run profilemenu "" "$(key $F12 200)$(downs 7 210)$(key $ENTER 250)$(key $DOWN 260)265 shot menu.ppm\n$(key $ENTER 270)280 type Mine\n$(key $ENTER 310)325 shot made.ppm\n340 quit\n"
check_file profilemenu profiles/mine/profile.txt "^name=Mine$" "New Profile in the menu"
check_log profilemenu "new profile Mine" "the PC runs as it"

echo "Video > Mode and Sync Time Now"
# Video (the ninth item), Mode: 720p on a Pi 4, for the next start.
mkdir -p "$OUT/videomode"
cp "$HERE/../../sdcard/video.txt" "$HERE/../../sdcard/config.txt" "$OUT/videomode/"
BMDOS_DISPLAY=composite run videomode "" "$(key $F12 200)$(downs 8 210)$(key $ENTER 255)265 shot video.ppm\n$(downs 1 270)$(key $ENTER 300)312 shot modes.ppm\n$(key $UP 320)$(key $ENTER 330)345 shot after.ppm\n400 quit\n"
check_file videomode video.txt "^hdmi_mode=4$" "720p kept in video.txt"

# Network (the eleventh item), Sync Time Now (eight down). The simulator's
# clock takes a moment to set, as a time server would.
BMDOS_IP=192.0.2.1 run clock "" "$(key $F12 200)$(downs 10 205)$(key $ENTER 260)$(downs 8 270)315 shot unset.ppm\n$(key $ENTER 320)350 shot syncing.ppm\n450 shot set.ppm\n500 quit\n"
check_log clock "clock sync asked for" "Sync Time Now asks for the time"
differ clock unset syncing
differ clock syncing set
check_no_log clock "reboot requested" "nothing else is chosen"
run clockoff "" "$(key $F12 200)$(downs 10 205)$(key $ENTER 260)$(downs 8 270)$(key $ENTER 315)340 shot off.ppm\n350 quit\n"
check_no_log clockoff "clock sync asked for" "not without a network"

echo "Web UI requests and the power key"
run reboot "" '200 webui reboot\n260 quit\n'
check_log reboot "reboot requested" "reboots"
run coldstart "" '200 webui coldstart\n400 quit\n'
check_log coldstart "web UI: restart" "restarts the PC"
run powerkey "" "$(key $POWER 200)260 quit\n"
check_log powerkey "power off requested" "the power key powers off"

if [ -n "${BMDOS_GAME:-}" ]; then
    echo "A game: $BMDOS_GAME"
    mkdir -p "$OUT/game/dos"
    cp "$BMDOS_GAME" "$OUT/game/dos/game.zip"
    (cd "$OUT/game" && printf "$(key $ENTER 200)900 shot shot\n901 audio\n902 quit\n" | \
        BMDOS_CMDLINE="root=. content=./dos/game.zip" "$SIM" > log.txt 2>&1)
    check_log game "starting \./dos/game\.zip" "the game's ZIP is the content"
    check_no_log game "audio underrun \\(" "no sound underruns"
    echo "      (its screen: out/game/shot.ppm)"
fi

echo
if [ $FAILED -eq 0 ]; then
    echo "All tests passed."
else
    echo "$FAILED test(s) failed."
fi
exit $((FAILED > 0))
