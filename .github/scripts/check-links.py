"""Every relative link of the markdown of the repository leads to a file that is there, the guides move with the code"""

import os
import re
import subprocess
import sys
import urllib.parse

LINK = re.compile(r"\]\(([^)\s]+)\)")
NESTED = [["SDKs", name] for name in ("native", "web", "godot", "unity")]  # Repositories of their own inside this folder

broken = []

# The markdown git keeps, not what builds download; the SDKs are repositories of their own
paths = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard", "*.md"], capture_output=True, text=True, check=True).stdout.split()

for path in paths:
    if path.startswith("SDKs/"):
        continue

    root = os.path.dirname(path)
    text = open(path, encoding="utf-8").read()
    # Code in the text isn't a link
    text = re.sub(r"```.*?```", "", text, flags=re.S)
    text = re.sub(r"`[^`\n]*`", "", text)

    for match in LINK.finditer(text):
        target = urllib.parse.unquote(match.group(1).split("#")[0])

        if not target or "://" in target or target.startswith("mailto:"):
            continue

        resolved = os.path.normpath(os.path.join(root, target))

        # The SDKs other than the CLI and the repositories beside this one aren't in a clone of it, they get a link to GitHub
        if resolved.startswith("..") or resolved.split(os.sep)[:2] in NESTED or not os.path.exists(resolved):
            broken.append(f"{path}: {match.group(1)}")

print("\n".join(broken) or "every link leads somewhere")
sys.exit(1 if broken else 0)
