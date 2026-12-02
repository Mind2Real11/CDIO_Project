#!/bin/sh
set -eu

project="$HOME/smart_lock/source/smart_clock"
url="http://127.0.0.1:19484/monitor"
profile="${XDG_STATE_HOME:-$HOME/.local/state}/smart-lock/monitor-browser"
mkdir -p "$profile"

for attempt in $(seq 1 45); do
    if curl -fsS --noproxy '*' --connect-timeout 1 --max-time 2 "$url" -o /dev/null 2>/dev/null; then
        /usr/bin/python3 "$project/deploy/portrait.py" || true
        exec /usr/bin/chromium-browser --user-data-dir="$profile" --no-first-run --no-default-browser-check --disable-session-crashed-bubble --kiosk "$url"
    fi
    sleep 1
done

printf '%s\n' 'Smart lock monitor did not start on localhost:19484.' >&2
exit 1
