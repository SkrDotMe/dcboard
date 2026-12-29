#!/bin/sh
# clock.sh - the clock, times and reports. The time of day is given to the program.
. "$(dirname "$0")/lib.sh"
export TZ=EET-2EEST,M3.5.0/3,M10.5.0/4 DCBOARD_DIR="$T/b"; mkdir b
d() { "$BIN" "$@" 2>&1; }
code() { "$BIN" "$@" >/dev/null 2>&1; echo $?; }
at() { DCB_NOW=$(date -d "$1" +%s); export DCB_NOW; }
runs() { d status | cut -d' ' -f1,2; }
NOWFILE=$HOME/.local/state/dcboard/now

at "2026-12-23 09:00"
d project AB Things >/dev/null
for i in 1 2 3 4; do d add "task $i" >/dev/null; done
is "no clock" "" "$(d status)"
is "no clock: the code" 3 "$(code status)"
is "no clock: json" null "$(d status --json)"
is "nothing to stop" 3 "$(code stop)"

# a move does not start the clock, but a finished card stops it
conf() { mkdir -p "$HOME/.config/dcboard"; echo "$1" >"$HOME/.config/dcboard/config"; }
is "a move starts no clock" "" "$(d move 4 doing | sed 1d)"
is "a move starts no clock: status" 3 "$(code status)"
d start 4 >/dev/null
is "another card comes: the clock goes on" "AB-4 0:00" "$(d move 3 doing >/dev/null; runs)"
has "the card with the clock is done" "□ AB-4  0:00" "$(d move 4 done)"
is "it stopped" 3 "$(code status)"
conf 'auto_clock = no'
is "auto_clock = no is the same" "" "$(d move 4 doing | sed 1d)"
d move 3 backlog >/dev/null; d move 4 backlog >/dev/null
conf 'auto_clock = yes'

# every row of chapter 6.1, when a move starts it too
has "a card to the clock column starts it" "● AB-1  the clock runs" "$(d move 1 doing)"
at "2026-12-23 10:24"
is "status" "AB-1 1:24 task 1" "$(d status)"
x=$(d move 2 doing)
has "another card: the first one stops" "□ AB-1  1:24" "$x"
has "another card: it starts" "● AB-2" "$x"
at "2026-12-23 10:30"
is "a card without the clock leaves" "AB-1  In progress → Review" "$(d move 1 review)"
is "the clock goes on" "AB-2 0:06" "$(runs)"
is "a move in the same column" "AB-2 0:06" "$(d move 2 doing --top >/dev/null; runs)"
has "the card with the clock leaves" "□ AB-2  0:06" "$(d move 2 done)"
is "no clock then" 3 "$(code status)"
has "start, whatever the column" "● AB-3" "$(d start 3 a note)"
is "the card stays" backlog "$(d list '@backlog' --json | python3 -c 'import json,sys; print([t["status"] for t in json.load(sys.stdin) if t["running"]][0])')"
has "start again" "already" "$(d start 3)"
is "start again: the clock is the same" 1 "$(grep -c 'start.*AB-3' b/time/*.log)"
at "2026-12-23 11:00"
has "stop" "□ AB-3  0:30" "$(d stop)"
ok "there is no file now" test ! -e "$NOWFILE"
has "the note" "a note" "$(d show 3)"
rm "$HOME/.config/dcboard/config"

# stopping afterwards
d start 1 >/dev/null; at "2026-12-24 08:00"
is "before it was started" 2 "$(code stop --at 10:59)"
is "not a time" 2 "$(code stop --at 25:00)"
has "in the evening before" "□ AB-1  5:30" "$(d stop --at 16:30)"
d start 1 >/dev/null; at "2026-12-24 07:00"
has "the machine's clock was set back" "0:00" "$(d stop)"
is "and the log is whole" 0 "$(d check | grep -c 'passed over')"

# the file now is only a copy
at "2026-12-24 09:00"; d start 1 >/dev/null; at "2026-12-24 09:10"
rm "$NOWFILE"; is "it is lost" "AB-1 0:10" "$(runs)"
d start 2 >/dev/null; cp "$NOWFILE" old; at "2026-12-24 09:20"; d start 3 >/dev/null; cp old "$NOWFILE"
is "it is old" "AB-3 0:00" "$(runs)"
echo nonsense >"$NOWFILE"; is "it is broken" "AB-3 0:00" "$(runs)"
d stop >/dev/null; is "stop with a broken one" 3 "$(code status)"

# two boards
mkdir c; d start 1 >/dev/null
DCBOARD_DIR=$T/c "$BIN" project CD >/dev/null; DCBOARD_DIR=$T/c "$BIN" add other >/dev/null
at "2026-12-24 10:00"
has "status is the same everywhere" "AB-1 0:40" "$(DCBOARD_DIR=$T/c "$BIN" status)"
has "a clock on another board stops" "□ AB-1  0:40" "$(DCBOARD_DIR=$T/c "$BIN" start 1)"
is "it has ended there" 0 "$(d list --json | grep -c '"running":true')"
at "2026-12-24 10:05"
has "stop from anywhere" "□ CD-1  0:05" "$(d stop)"
d start 1 >/dev/null; mv b gone
has "a board that is gone does not prevent work" "● CD-1" "$(DCBOARD_DIR=$T/c "$BIN" start 1)"
mv gone b; DCBOARD_DIR=$T/c "$BIN" stop >/dev/null; d --board "$T/b" stop >/dev/null

# time afterwards
rm -rf b; mkdir b; at "2026-12-23 12:00"
d project AB Things >/dev/null; d add --estimate 1h --tag x --tag y '=one, "1"' >/dev/null; d add two >/dev/null; d project ZZ >/dev/null
P="-p AB"
has "a length" "0:45  today 11:15-12:00" "$(d log $P 1 45m)"
has "from and to" "1:15  today 09:00-10:15" "$(d log $P 2 9:00-10:15 the note)"
has "until now" "0:30  today 11:30-12:00" "$(d log $P 2 11.30-now)"
has "it was recorded already" "0:30 of it was recorded already" "$(d log $P 2 11.30-now)"
has "yesterday" "1:30  yesterday 13:00-14:30" "$(d log $P 1 yesterday 13-14:30)"
has "over midnight" "3:00  21 Dec 23:00-02:00" "$(d log $P 1 mon 23-2)"
has "a date" "1:00  1 Dec 08:00-09:00" "$(d log $P 1 1.12. 8-9)"
is "not yet" 2 "$(code log $P 1 13-14)"
is "a day without times" 2 "$(code log $P 1 yesterday 2h)"
is "no time" 2 "$(code log $P 1 sometime)"
is "an empty time" 2 "$(code log $P 1 9-9:00x)"
at "2026-12-24 00:30"
has "after midnight: the evening" "1:15  yesterday 23:00-00:15" "$(d log $P 2 23-0:15)"
is "log does not touch the clock" 3 "$(code status)"

# reports
at "2026-12-27 12:00"
total() { d report "$@" --json | python3 -c 'import json,sys; r=json.load(sys.stdin); print(r["total"]//60, *["%s:%d" % (x["name"], x["time"]//60) for x in r["rows"]])'; }
is "by task" "525 AB-1:315 AB-2:210" "$(total)"
is "by project" "525 AB:525" "$(total --by project)"
is "by tag; the total has a task once" "525 x:315 y:315 None:210" "$(total --by tag)"
is "by day: 23-2 is of one day" "525 2026-12-21:180 2026-12-22:90 2026-12-23:255" "$(total --by day)"
is "a project without time" 0 "$(total -p ZZ)"
is "last week" 0 "$(total --last-week)"
is "month" "585 AB-1:375 AB-2:210" "$(total --month)"
is "from" "585 AB-1:375 AB-2:210" "$(total --from 1.12.)"
is "to" "60 AB-1:60" "$(total --from 1.12. --to 20.12.)"
is "backwards" 2 "$(code report --from today --to yesterday)"
is "bad by" 2 "$(code report --by hour)"
is "rounded for each task and day" "600 AB-1:360 AB-2:240" "$(total --round 1h)"
mkdir -p "$HOME/.config/dcboard"; echo 'day_start = 0:00' >"$HOME/.config/dcboard/config"
is "the day changes at midnight" "525 2026-12-21:60 2026-12-22:210 2026-12-23:240 2026-12-24:15" "$(total --by day)"
rm "$HOME/.config/dcboard/config"
has "the week" "Week 52, 21–27 December 2026" "$(d report)"
has "over the year" "Week 53, 28 December 2026 – 3 January 2027" "$(at '2027-01-01 12:00'; d report)"
has "too few to tell" "too few" "$(d move $P 1 done >/dev/null; d report)"
for i in 1 2 3 4; do k=$(d add $P --estimate 1h "e $i"); d log "$k" 1.11. $i-$((i + 2)) >/dev/null; d move "$k" done >/dev/null; done
has "the estimates" "5 tasks done took 2.0 times" "$(d report)"
d report --csv >r.csv
is "csv" "7 525 3 ok" "$(python3 - <<'X'
import csv
r = list(csv.DictReader(open('r.csv', newline='')))
o = [x for x in r if x['title'] == "'=one, \"1\""]
print(len(r), sum(int(x['minutes']) for x in r), len(o), 'ok' if any(x['note'] == 'the note' for x in r) else r)
X
)"
is "csv, rounded" 600 "$(d report --csv --round 1h | python3 -c 'import csv,sys; print(sum(int(x["minutes"]) for x in csv.DictReader(sys.stdin)))')"
rm b/projects/AB/AB-2.md
has "a deleted task counts" "AB-2  (deleted)" "$(d report)"
has "colors" "$(printf '\033')[36;1mWeek" "$(d report --color always)"
is "ascii" 0 "$(LC_ALL=C d report | LC_ALL=C grep -c '[^ -~]')"

# daylight saving: the length is what really went
at "2026-10-25 12:00"
has "the night of 25 hours" "3:00  today 02:00-04:00" "$(d log $P 1 2-4)"
is "in the report" "180 2026-10-24:120 2026-10-25:60" "$(total --by day --from yesterday)"
finish clock
