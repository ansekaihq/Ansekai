#!/usr/bin/env bash
# Counts the security updates of the system that wait, with the day each was first seen; the server raises an alert after a week
# The lists come from apt-daily.timer, nothing is installed here: updates go in with a release, while the rooms are gone

set -euo pipefail

file=/var/lib/ansekai/os-updates.json
mapfile -t waiting < <(apt-get -s -o Debug::NoLocking=1 upgrade 2>/dev/null | awk '/^Inst / && /-security/ { print $2 }' | sort -u)

python3 - "$file" "${waiting[@]}" <<'EOF'
import json, os, sys, time

path, names = sys.argv[1], sys.argv[2:]

try:
    seen = json.load(open(path)).get("packages", {})
except (OSError, ValueError):
    seen = {}

now = int(time.time())
packages = {name: seen.get(name, now) for name in names}
json.dump({"security": len(packages), "since": min(packages.values()) if packages else 0, "packages": packages}, open(path + ".part", "w"))
os.chmod(path + ".part", 0o644)
os.replace(path + ".part", path)
EOF
