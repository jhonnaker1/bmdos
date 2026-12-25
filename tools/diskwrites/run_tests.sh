#!/bin/bash
#
# Tests src/port/diskwrites.c (disk images' writes, gathered, and
# reads, fetched ahead) on the PC.
#
#   tools/diskwrites/run_tests.sh
#
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
rm -rf "$HERE/build"
mkdir -p "$HERE/build"
cd "$HERE/build"
${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -DBMDOS_HOST_LIBC -fsanitize=address,undefined \
    -o diskwrites_test "$HERE/test.c"
./diskwrites_test
rm -f image0 image1 image2
echo "All tests passed."
