#!/bin/sh
# Record one completed step and redraw the shared single-line progress bar.
label=$1
directory=${KEYSMASH_PROGRESS_DIR:?}
total=${KEYSMASH_PROGRESS_TOTAL:?}

lock="$directory/lock"
while ! mkdir "$lock" 2>/dev/null; do
    sleep 0.01 2>/dev/null || sleep 1
done

mktemp "$directory/done.XXXXXX" >/dev/null || {
    rmdir "$lock"
    exit 1
}
set -- "$directory"/done.*
count=$#

if [ "$count" -gt "$total" ]; then
    count=$total
fi
percent=$((count * 100 / total))

width=24
filled=$((percent * width / 100))
bar=
i=0
while [ "$i" -lt "$width" ]; do
    if [ "$i" -lt "$filled" ]; then
        bar="${bar}#"
    else
        bar="${bar}-"
    fi
    i=$((i + 1))
done

rmdir "$lock"

if [ "${KEYSMASH_PROGRESS_TTY:-0}" = 1 ]; then
    printf '\r[%s] %3d%% (%2d/%2d) %-36.36s' "$bar" "$percent" "$count" "$total" "$label"
elif [ "$count" -eq "$total" ]; then
    printf '[%s] %3d%% (%d/%d) %s\n' "$bar" "$percent" "$count" "$total" "$label"
fi
