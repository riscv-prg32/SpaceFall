#!/bin/sh
# Host tests: the game logic, persistence and every microSD path, under
# AddressSanitizer and UndefinedBehaviorSanitizer. Writes build/shots/*.ppm.
set -eu
cd "$(dirname "$0")/.."
PRG32_ROOT="${PRG32_ROOT:-../PRG32}"
mkdir -p build/shots
"${CC:-cc}" -std=c99 -g -O1 -Wall -Wextra -Werror -DSPACEFALL_HOST \
  -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I "$PRG32_ROOT/components/prg32/include" \
  -I "$PRG32_ROOT/components/prg32_audio/include" -I src \
  tests/test_game.c -o build/test_game
# The groups do not depend on each other: run them side by side.
GROUPS_="basics network attract bosses random games1 games2 games3 games4 rescue"
for g in $GROUPS_; do
  { code=0; ./build/test_game build/shots "$g" > "build/test-$g.log" 2>&1 || code=$?; echo $code > "build/test-$g.status"; } &
done
wait
bad=0
for g in $GROUPS_; do
  cat "build/test-$g.log"
  [ "$(cat "build/test-$g.status")" = 0 ] || { bad=1; echo "GROUP FAILED: $g"; }
done
snares=$(cat build/test-games*.log | sed -n "s/.*frames, \([0-9]*\) snares.*/\1/p" | awk "{s+=\$1} END{print s+0}")
[ "$snares" -gt 0 ] || { bad=1; echo "FAIL no warden cast its snare in any full game"; }
total=$(cat build/test-*.log | awk '/ checks, /{c+=$1; f+=$3} END{print c " checks, " f " failures"}')
echo "total: $total"
exit $bad
