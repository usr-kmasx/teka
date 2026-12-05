#!/usr/bin/env bash
set -euo pipefail

fixture=$(mktemp -d /tmp/teka-media.XXXXXX)
trap 'rm -rf -- "$fixture"' EXIT
export TEKA_TEST_PACTL="$fixture/pactl"
export TEKA_TEST_AUDIO_CALLS="$fixture/calls"
cat > "$TEKA_TEST_PACTL" <<'MOCK'
#!/bin/bash
printf '%s\n' "$*" >>"$TEKA_TEST_AUDIO_CALLS"
MOCK
chmod +x "$TEKA_TEST_PACTL"
PATH="$fixture:$PATH" timeout 15 "$1"
