#!/bin/sh
# Run one build/install command quietly, printing output only on failure, then
# advance the progress line when a progress session is active.
label=$1
shift
if [ "${1:-}" = "--" ]; then
    shift
fi

log=$(mktemp "${TMPDIR:-/tmp}/keysmash-step.XXXXXX") || exit 1
if "$@" >"$log" 2>&1; then
    rm -f "$log"
    if [ -n "${KEYSMASH_PROGRESS_DIR:-}" ] && [ -n "${KEYSMASH_PROGRESS_TOTAL:-}" ]; then
        sh "$(dirname -- "$0")/progress-tick.sh" "$label"
    fi
    exit 0
fi

status=$?
if [ "${KEYSMASH_PROGRESS_TTY:-0}" = 1 ] && [ -n "${KEYSMASH_PROGRESS_DIR:-}" ]; then
    printf '\n' >&2
fi
cat "$log" >&2
rm -f "$log"
exit "$status"
