#!/bin/sh
# many.sh - eight programs change the same board at the same time
. "$(dirname "$0")/lib.sh"
export DCBOARD_DIR="$T/b"; mkdir b
"$BIN" project AB >/dev/null
worker() {
    for i in 1 2 3 4 5 6 7 8; do
        k=$("$BIN" add "worker $1 task $i") || echo "add $1 $i" >>errors
        echo "$k" >>keys
        "$BIN" move "$k" doing >/dev/null || echo "move $1 $i" >>errors
    done
}
for w in 1 2 3 4 5 6 7 8; do worker $w & done
wait
[ -f errors ] && cat errors
# and the clock: whoever is the last, there is one
for w in 1 2 3 4 5 6 7 8; do
    (for i in 1 2 3 4; do "$BIN" start $((w * 8 - i)) >/dev/null || echo "start $w $i" >>errors; done) &
done
wait
is "one clock runs" 1 "$("$BIN" list --json | grep -c '"running":true')"
is "status tells the same" "$("$BIN" list --json | grep '"running":true' | grep -o 'AB-[0-9]*')" "$("$BIN" status | cut -d' ' -f1)"
is "all others have ended" $(($(cat b/time/*.log | grep -c ' start ') - 1)) "$(cat b/time/*.log | grep -c ' stop ')"
is "no errors" "" "$(cat errors 2>/dev/null)"
is "64 different keys" 64 "$(sort -u keys | wc -l)"
is "64 tasks, all moved" 64 "$("$BIN" list @doing --json | grep -c '"key"')"
is "the moves are in the log" 64 "$(cat b/time/*.log | grep -c ' move ')"
is "one log" 1 "$(ls b/time | wc -l)"
is "all ranks differ" 64 "$(grep -h '^rank' b/projects/AB/*.md | sort -u | wc -l)"
ok "check" "$BIN" check
finish many
