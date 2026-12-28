#!/bin/sh
# cli.sh - the commands, as they are used
. "$(dirname "$0")/lib.sh"
d() { "$BIN" "$@" 2>&1; }
code() { "$BIN" "$@" >/dev/null 2>&1; echo $?; }
B=$HOME/.local/share/dcboard

has "no board" "no board yet" "$(d list)"
is "no board: nothing is made" "" "$(ls -A "$HOME")"
is "no board: add" 3 "$(code add x)"
is "new project" SPARK "$(d project spark Spark arena)"
is "again" 1 "$(code project SPARK)"
is "bad key" 1 "$(code project ../x)"
is "add" SPARK-1 "$(d add --priority high --tag arena --due 2026-12-30 --estimate 3h Mouse lock)"
is "add: odd title" SPARK-2 "$(d add -- '--- "x": #y')"
is "its title" '--- "x": #y' "$(d list --json | python3 -c 'import json,sys; print(json.load(sys.stdin)[1]["title"])')"
is "bad date" 2 "$(code add --due 31.2. x)"
is "bad estimate" 2 "$(code add --estimate 3 x)"
is "bad tag" 2 "$(code add --tag 'a,b' x)"
is "bad option" 2 "$(code list --nothing)"
is "bad command" 2 "$(code jump)"
is "two lines" 1 "$(code add 'a
b')"
is "no such task" 3 "$(code show SPARK-9)"
is "no such column" 3 "$(code move 1 nowhere)"
is "move" "SPARK-1  Backlog → In progress" "$(d move spark-1 in progress | head -1)"
is "move: by number" "SPARK-1  In progress → Done" "$(d move 1 done | head -1)"
has "done has its day" "done: $(date +%F)" "$(cat "$B/projects/SPARK/SPARK-1.md")"
d move 1 doing >/dev/null
is "done is cleared" "done:" "$(grep '^done' "$B/projects/SPARK/SPARK-1.md")"
is "the log has the moves" 3 "$(grep -c ' move SPARK-1/' "$B"/time/*.log)"
is "check" 0 "$(code check)"

# order
for i in 3 4 5; do d add "task $i" >/dev/null; done
keys() { d list "$@" --json | python3 -c 'import json,sys; print(*[t["key"][6:] for t in json.load(sys.stdin)])'; }
is "order" "2 3 4 5" "$(keys @backlog)"
d move 5 backlog --top >/dev/null
is "to the top" "5 2 3 4" "$(keys @backlog)"
d move 2 backlog --bottom >/dev/null
is "to the bottom" "5 3 4 2" "$(keys @backlog)"

# filters
is "tag" 1 "$(keys '#arena')"
is "priority" 1 "$(keys '!high')"
is "not" "5 3 4 2" "$(keys -#arena)"
is "word" "5 3 4" "$(keys TASK)"
is "without a word" "2 1" "$(keys -task)"
is "bad filter" 2 "$(code list due:maybe)"

# a file made by hand; nothing but the changed lines is written
F=$B/projects/SPARK/SPARK-60.md
printf -- '---\n# mine\ntitle: By hand   # yes\nzz: [1]\n---\nText\n' >"$F"
cp "$F" by-hand; d list >/dev/null; d check >/dev/null; d show 60 >/dev/null
ok "reading writes nothing" cmp "$F" by-hand
d move 60 review >/dev/null
is "only new lines" "" "$(grep -vxFf "$F" by-hand)"
is "numbers go on from the highest" SPARK-61 "$(d add after)"
mkdir "$B/projects/SPARK/trash"; mv "$B/projects/SPARK/SPARK-61.md" "$B/projects/SPARK/trash/"
is "a number in the trash is not used" SPARK-62 "$(d add after)"
rm "$B/projects/SPARK/SPARK-62.md"

# hostile files
printf -- '---\ntitle: "x"\n---\n' | sed "s/x/a$(printf '\033')]52;c;eA==$(printf '\007')b/" >"$B/projects/SPARK/SPARK-70.md"
is "no control characters get out" 0 "$( (d list; d show 70; d list --json; d check) | tr -d '\n\011' | grep -c '[[:cntrl:]]')"
printf 'broken\n' >"$B/projects/SPARK/SPARK-71.md"
is "a broken task is not written" 1 "$(code move 71 done)"
is "and stays" broken "$(cat "$B/projects/SPARK/SPARK-71.md")"
ln -s /etc/passwd "$B/projects/SPARK/SPARK-72.md"
has "a link is not followed" "symbolic link" "$(d show 72)"
mkfifo "$B/projects/SPARK/SPARK-73.md"
ok "a pipe does not stop it" timeout 10 "$BIN" list
is "check tells" 1 "$(code check)"
rm "$B"/projects/SPARK/SPARK-7?.md
is "check again" 0 "$(code check)"
printf 'columns = a a !\ntitle.zz = x\nnonsense\n' >"$B/projects/SPARK/project.new"
cp "$B/projects/SPARK/project" keep; mv "$B/projects/SPARK/project.new" "$B/projects/SPARK/project"
has "a task is never hidden" "Not in any column" "$(d list)"
cp keep "$B/projects/SPARK/project"

# time
L=$(ls "$B"/time/*.log)
cat >>"$L" <<X
2026-12-23T10:40:00+02:00 set 7f3a91c2 2026-12-23T09:00:00+02:00 2026-12-23T10:30:00+02:00 SPARK-1 note
2026-12-23T10:40:00+02:00 set 7f3a91c3 2026-12-23T10:00:00+02:00 2026-12-23T11:00:00+02:00 SPARK-60
nonsense
X
has "time" "1:30/3:00" "$(d show 1)"
has "an overlap" "overlap by 0:30" "$(d check)"
has "a bad line" "passed over" "$(d check)"
is "these are only notes" 0 "$(code check)"

# colors
is "none in a pipe" 0 "$(d list | grep -c "$(printf '\033')")"
has "asked for" "$(printf '\033')[33;1m▲" "$(d list --color always)"
is "never" 0 "$(d list --color never | grep -c "$(printf '\033')")"
mkdir -p "$HOME/.config/dcboard"; echo 'theme = nord' >"$HOME/.config/dcboard/config"
has "a theme" "[38;2;" "$(COLORTERM=truecolor d list --color always)"
has "a theme in 256 colors" "[38;5;" "$(d list --color always)"
has "16 colors" "[33;1m▲" "$(TERM=xterm d list --color always)"
is "ascii" 0 "$(LC_ALL=C d list | LC_ALL=C grep -c '[^ -~]')"
rm "$HOME/.config/dcboard/config"

# another machine with the same name
rm -r "$HOME/.local/state"
d move 1 review >/dev/null
has "a log has a part of its id in its name" "-$(sed -n '1s/.* \(....\)....$/\1/p' "$L").log" "$L"
is "a log that is not ours is left alone" 2 "$(ls "$B"/time/*.log | wc -l)"

# where the board is
is "a folder that is not there" 3 "$(code --board "$T/none" list)"
is "nor made" 3 "$(code --board "$T/none" project ABC)"
ok "really" test ! -e "$T/none"
mkdir -p repo/.dcboard repo/sub
(cd repo/sub && "$BIN" project REPO >/dev/null)
ok "the board of a repository" test -f repo/.dcboard/projects/REPO/project
is "rights" 600 "$(stat -c %a "$B/projects/SPARK/SPARK-2.md")"

# git: chapter 8
G="git -c user.name=t -c user.email=t@example.com -c init.defaultBranch=main -c commit.gpgsign=false"
export DCBOARD_DIR="$T/one"; mkdir one
d project GIT >/dev/null; for i in 1 2 3; do d add "task $i" >/dev/null; done
$G -C one init -q; $G -C one add -A; $G -C one commit -qm a
is "the lock is not in git" 0 "$($G -C one ls-files | grep -c lock)"
$G clone -q one two
d move 1 doing >/dev/null
(DCBOARD_DIR=$T/two; HOME=$T/home2; mkdir "$HOME"; d move 2 review; d move 2 done) >/dev/null
$G -C one add -A; $G -C one commit -qm one; $G -C two add -A; $G -C two commit -qm two
ok "different tasks and logs merge" $G -C one pull -q --no-rebase --no-edit ../two main
is "both changes are there" "backlog 1 doing 1 done 1" "$(d list --json | python3 -c 'import json,sys,collections as c
print(*[x for k,v in sorted(c.Counter(t["status"] for t in json.load(sys.stdin)).items()) for x in (k,v)])')"
is "and it is whole" 0 "$(code check)"
$G -C two pull -q --no-rebase --no-edit ../one main
d add mine >/dev/null; (DCBOARD_DIR=$T/two; HOME=$T/home2; d add theirs) >/dev/null
$G -C one add -A; $G -C one commit -qm one; $G -C two add -A; $G -C two commit -qm two
$G -C one pull -q --no-rebase --no-edit ../two main >/dev/null 2>&1
has "the same number twice" "conflict of git" "$(d show 4)"
is "a conflict is not written to" 1 "$(code move 4 done)"

# renumber: both of them get a file, and the times follow the one that moves
(cd one/projects/GIT && $G show main:projects/GIT/GIT-4.md >mine.md && $G show FETCH_HEAD:projects/GIT/GIT-4.md >GIT-4.md)
d log GIT-4 today 0:01-0:02 >/dev/null
mv one/projects/GIT/GIT-4.md one/projects/GIT/theirs.md; mv one/projects/GIT/mine.md one/projects/GIT/GIT-4.md
is "the next free number" "GIT-5" "$(cd one/projects/GIT; d renumber theirs.md)"
has "the title" "theirs" "$(d show 5)"
has "its time followed" "0:01" "$(d show 5)"
is "the other has none" 0 "$(d show 4 --json | grep -c '"seconds":60')"
is "both are whole" 0 "$(code check)"
cp one/projects/GIT/GIT-5.md one/projects/GIT/copy.md
is "a copy, named from the board" "GIT-6" "$(d renumber projects/GIT/copy.md)"
is "all uids differ" 6 "$(cat one/projects/GIT/GIT-*.md | grep '^uid' | sort -u | wc -l)"
is "and nothing is wrong" 0 "$(code check)"
is "not a task" 22 "$(code renumber one/projects/GIT/project)$(code renumber one/projects/GIT)"
is "nor of the trash or outside" 2 "$(code renumber /etc/passwd)"
is "not there" 3 "$(code renumber nope.md)"
is "one file" 2 "$(code renumber)"
finish cli
