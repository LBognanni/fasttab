"""Set KWin's current-application shortcuts through the running KDE session."""

import json
import os
from pathlib import Path
import subprocess
import sys


STATE = Path(os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state") / "fasttab/shortcuts.json"
WALK = "Walk Through Windows"
APP = WALK + " of Current Application"
REVERSE = " (Reverse)"
META_TAB = 0x10000000 | 0x01000001  # Qt::MetaModifier | Qt::Key_Tab
SHIFT = 0x02000000


def call(method, signature, *args):
    cmd = ["busctl", "--user", "--json=short", "call", "org.kde.kglobalaccel",
           "/kglobalaccel", "org.kde.KGlobalAccel", method, signature]
    result = subprocess.check_output(cmd + list(map(str, args)), text=True)
    return json.loads(result)["data"][0] if result.strip() else None


def action(name):
    return [4, "kwin", name, "KWin", "Toggle Overview" if name == "Overview" else name]


def keys(name):
    # Each KGlobalAccel sequence is a struct containing up to four Qt keys.
    return sorted(seq for (seq,) in call("shortcutKeys", "as", *action(name)))


def apply(bindings):
    # Release the old owners before assigning either half of the shortcut pair.
    for name, sequences in bindings.items():
        if keys(name) != sequences:
            values = [v for seq in sequences for v in [len(seq), *seq]]
            call("setForeignShortcutKeys", "asa(ai)", *action(name), len(sequences), *values)
    if any(keys(name) != seqs for name, seqs in bindings.items()):
        raise RuntimeError("KDE did not confirm the requested shortcuts")


def configure():
    changes = {}
    for key, suffix in [(META_TAB, ""), (META_TAB | SHIFT, REVERSE)]:
        target = APP + suffix
        owner = call("action", "i", key)
        if owner[:2] == ["kwin", target]:
            continue
        sequence = [key, 0, 0, 0]
        if owner:
            if owner[0] != "kwin" or owner[1] not in ("Overview", WALK + suffix):
                raise RuntimeError(f"Shortcut already assigned to {owner[0]}: {owner[1]}")
            name = owner[1]
            previous = changes.setdefault(name, keys(name))
            previous.remove(sequence)
            if name == "Overview" and not previous:
                raise RuntimeError("Super+Tab is the only Overview shortcut")
        changes[target] = sorted(keys(target) + [sequence])
    if changes:
        original = {name: keys(name) for name in changes}
        STATE.parent.mkdir(parents=True, exist_ok=True)
        try:
            apply(changes)
            STATE.write_text(json.dumps([original, changes]))
        except Exception:
            apply(dict(reversed(original.items())))
            raise
    print("Super+Tab and Super+Shift+Tab switch windows of the current application.")


def restore():
    if not STATE.exists():
        return
    original, installed = json.loads(STATE.read_text())
    if all(keys(name) == seqs for name, seqs in installed.items()):
        apply(dict(reversed(original.items())))
        print("Restored previous Super+Tab shortcuts.")
    else:
        print("Leaving manually changed KDE shortcuts in place.")
    STATE.unlink()


if __name__ == "__main__":
    try:
        if sys.argv[1] == "restore":
            restore()
        else:
            configure()
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(f"FastTab: {error}")
