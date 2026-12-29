#!/bin/sh
# Run a make target while updating one progress line based on completed steps.
make_command=$1
target=$2
shift 2

dry_log=$(mktemp "${TMPDIR:-/tmp}/keysmash-dry.XXXXXX") || exit 1
state_dir=

cleanup()
{
    rm -f "$dry_log"
    if [ -n "$state_dir" ]; then
        rm -rf "$state_dir"
    fi
}
trap cleanup EXIT HUP INT TERM

if ! "$make_command" --no-print-directory -s -n "$target" "$@" >"$dry_log" 2>&1; then
    cat "$dry_log" >&2
    exit 1
fi

total=$(grep -c 'tools/run-step\.sh' "$dry_log" || true)
if [ "$total" -eq 0 ]; then
    "$make_command" --no-print-directory "$target" "$@"
    exit $?
fi

state_dir=$(mktemp -d "${TMPDIR:-/tmp}/keysmash-progress.XXXXXX") || exit 1
if [ -t 1 ]; then
    tty=1
else
    tty=0
fi

KEYSMASH_PROGRESS_DIR=$state_dir
KEYSMASH_PROGRESS_TOTAL=$total
KEYSMASH_PROGRESS_TTY=$tty
export KEYSMASH_PROGRESS_DIR KEYSMASH_PROGRESS_TOTAL KEYSMASH_PROGRESS_TTY

if [ "$tty" -eq 1 ]; then
    printf '\r[------------------------]   0%% (%2d/%2d) %-36.36s' 0 "$total" "Starting..."
fi

"$make_command" --no-print-directory "$target" "$@"
status=$?

if [ "$tty" -eq 1 ]; then
    printf '\n'
fi
exit "$status"
