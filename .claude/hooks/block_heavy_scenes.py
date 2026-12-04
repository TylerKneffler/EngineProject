"""PreToolUse hook: refuse shell commands that launch the engine or a capture tool on a scene too heavy
for the dev PC (landscape_demo, manhattan_blockout; see AGENTS.md "Dev machine limits"). Commands that
only mention those scenes (grep, git, editing the scripts that build them) are allowed."""
import json
import re
import sys

LAUNCHERS = re.compile(r"(GameBackendCapture|SceneBackendCapture|Editor(\.alt)?\.exe|Game(\.alt)?\.exe)", re.I)
HEAVY = re.compile(r"(landscape_demo|manhattan_blockout)", re.I)

try:
    command = json.load(sys.stdin).get("tool_input", {}).get("command", "") or ""
except Exception:
    sys.exit(0)

if LAUNCHERS.search(command) and HEAVY.search(command):
    print(json.dumps({"hookSpecificOutput": {
        "hookEventName": "PreToolUse",
        "permissionDecision": "deny",
        "permissionDecisionReason": (
            "landscape_demo and manhattan_blockout freeze this dev PC (AGENTS.md, Dev machine limits). "
            "Use grass_test, spin_test or road_test \"City excerpt\" instead."),
    }}))
sys.exit(0)
