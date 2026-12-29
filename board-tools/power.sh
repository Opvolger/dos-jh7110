#!/bin/bash
# Usage: board-tools/power.sh on|off|toggle|state
# Board power through the Home Assistant plug. Prefer shutting the board down cleanly
# first (ssh ... sudo poweroff): a hard power cut has corrupted dpkg files before.
set -euo pipefail
# Settings: HA_URL, HA_ENTITY and HA_TOKEN or HA_TOKEN_FILE, for example in board-tools/local.env (not in git)
[ ! -f "$(dirname "$0")/local.env" ] || . "$(dirname "$0")/local.env"
HA=${HA_URL:?set HA_URL, for example http://homeassistant.local:8123}
ENTITY=${HA_ENTITY:?set HA_ENTITY, for example switch.board}
TOKEN=${HA_TOKEN:-$(tr -d '[:space:]' < "${HA_TOKEN_FILE:-$HOME/home-assistant.txt}")}

case "${1:-}" in
on|off) service=turn_$1 ;;
toggle) service=toggle ;;
state) service= ;;
*) echo "usage: $0 on|off|toggle|state" >&2; exit 1 ;;
esac

if [ -n "$service" ]; then
	curl -fsS -X POST -H "Authorization: Bearer $TOKEN" -H "Content-Type: application/json" \
		-d "{\"entity_id\":\"$ENTITY\"}" "$HA/api/services/switch/$service" >/dev/null
	sleep 1
fi
curl -fsS -H "Authorization: Bearer $TOKEN" "$HA/api/states/$ENTITY" |
	python3 -I -c 'import json, sys; print(json.load(sys.stdin)["state"])'
