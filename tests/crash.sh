#!/bin/sh
# crash.sh - the program dies, or the disk is full, at each step of writing
# usage: crash.sh PROGRAM CASE, where the cases 1-10 can run at the same time
. "$(dirname "$0")/lib.sh"
export DCBOARD_DIR="$T/b"
make_base() {
    mkdir -p "$HOME/.config/dcboard"; echo "auto_clock = yes" >"$HOME/.config/dcboard/config" # both files in one step
    mkdir b; "$BIN" project AB >/dev/null; "$BIN" add one >/dev/null; "$BIN" add two >/dev/null
    "$BIN" move 2 doing >/dev/null
    printf -- '---\ntitle: by hand\n---\n' >b/projects/AB/AB-3.md # its move ranks others too
    rm -rf base basehome; mv b base; cp -a "$HOME" basehome
}
make_base
steps=0
try() { # name, number of tasks before and after; then the command
    name=$1 before=$2 after=$3; shift 3
    for how in CRASH FULL; do
        i=0 clean=0
        while [ $clean -lt 4 ]; do # after the last step nothing happens any more
            i=$((i + 1))
            rm -rf b "$HOME"; cp -a base b; cp -a basehome "$HOME"
            env "DCB_$how=$i" "$BIN" "$@" >"$T/out" 2>&1; r=$?
            tmp=$(find b -name '.*.tmp' | wc -l)
            if [ $r = 0 ]; then clean=$((clean + 1)); continue; fi
            clean=0 steps=$((steps + 1))
            if [ $how = CRASH ]; then
                is "$name, dead at $i" 137 $r
            else
                is "$name, full at $i: nothing is left behind" 0 "$tmp"
                has "$name, full at $i: the user is told" "dcboard:" "$(cat "$T/out")"
            fi
            ok "$name, $how at $i: no errors after it" "$BIN" check
            # the clock is what it was, or what it was going to be
            c=$("$BIN" status | cut -d" " -f1)
            case " $CLOCKS " in *" ${c:-none} "*) ;; *) is "$name, $how at $i: the clock" "$CLOCKS" "$c";; esac
            n=$("$BIN" list --all --json | grep -c '"key"')
            [ "$n" = "$after" ] || is "$name, $how at $i: tasks" "$before" "$n"
            # a project that was finished is not made again
            # and a clock that has stopped is not stopped again
            [ -f b/projects/NEW/project ] || { [ "$1" = renumber ] && [ ! -e "b/$2" ]; } || { [ "$1" = stop ] && ! "$BIN" status >/dev/null; } ||
                ok "$name, $how at $i: it works after it" "$BIN" "$@"
        done
    done
}
CLOCKS="AB-2"
case $2 in
1) try add 3 4 add three ;;
2) CLOCKS="AB-2 AB-1"
   try move 3 3 move 1 doing ;;
3) CLOCKS="AB-2 none"
   try "move with new ranks" 3 3 move 2 backlog ;;
4) try "new project" 3 3 project NEW ;;
5) CLOCKS="AB-1 none"; rm -rf base/time basehome/.local/state
   try "the first move" 3 3 move 1 doing ;;
6) CLOCKS="AB-2 AB-3"
   try "start, no uid yet" 3 3 start 3 with a note ;;
7) CLOCKS="AB-2 none"
   try stop 3 3 stop ;;
8) try log 3 3 log 1 45m ;;
9) CLOCKS="AB-2 none CD-1"; mkdir other; export DCBOARD_DIR="$T/other"
   "$BIN" project CD >/dev/null; "$BIN" add there >/dev/null
   mv other otherbase; mv base b
   # b has the clock; the board that is saved and restored is both of them
   mkdir base; mv b base/b; mv otherbase base/other
   export DCBOARD_DIR="$T/b/other"; sed -i "s|^board = .*|board = $T/b/b|" basehome/.local/state/dcboard/now
   try "start on another board" 1 1 start 1 ;;
10) cp base/projects/AB/AB-1.md base/projects/AB/copy.md
   try renumber 3 4 renumber projects/AB/copy.md ;;
esac
finish "crash $2, $steps stops"
