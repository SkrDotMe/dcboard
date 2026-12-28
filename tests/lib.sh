# lib.sh - what the shell tests have in common
BIN=$(realpath "$1")
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
export HOME="$T/home" LC_ALL=C.UTF-8 TERM=xterm-256color
unset XDG_DATA_HOME XDG_CONFIG_HOME XDG_STATE_HOME DCBOARD_DIR NO_COLOR COLORTERM
mkdir "$HOME"; cd "$T" || exit 1
N=0; BAD=0
ok() { # what, then a command
    N=$((N + 1)); what=$1; shift
    "$@" >"$T/out" 2>&1 || { BAD=$((BAD + 1)); echo "FAILED: $what"; sed 's/^/    /' "$T/out"; }
}
is() { # what, wanted, got
    N=$((N + 1))
    [ "$2" = "$3" ] || { BAD=$((BAD + 1)); printf 'FAILED: %s\n  wanted: %s\n  got:    %s\n' "$1" "$2" "$3"; }
}
has() { case $3 in *"$2"*) N=$((N + 1));; *) is "$1" "...$2..." "$3";; esac; }
finish() { echo "$1: $N checks, $BAD failed"; [ $BAD = 0 ]; }
