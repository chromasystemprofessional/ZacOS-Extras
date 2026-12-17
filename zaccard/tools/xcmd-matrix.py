#!/usr/bin/env python3
"""Run the curated XCMD/XFCN compatibility matrix against the helper.

Cases live in xcmd-matrix-cases.json next to this script.  Paths in the case
file support $VARIABLE / ${VARIABLE} expansion, with defaults for the installed
HyperCard library location.  The helper runs one-shot in its normal sandbox.

Examples:
    xcmd-matrix.py --helper /path/to/zacos9-zaccard-xcmd
    xcmd-matrix.py --pyramids-fork /path/Home/.rsrc/Home \\
        --volume-root /path/to/mounted/volume --markdown zaccard/docs/xcmd-compat.md
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

DEFAULT_STACKS = str(Path.home() / ".local/share/zacos9/hypercard2/stacks")
VAR_RE = re.compile(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\}|\$([A-Za-z_][A-Za-z0-9_]*)")


def expand(text: str, env: dict[str, str]) -> str:
    def repl(match: re.Match[str]) -> str:
        name = match.group(1) or match.group(2)
        return env.get(name, match.group(0))
    return os.path.expanduser(VAR_RE.sub(repl, str(text)))


def parse_output(stdout: str) -> tuple[str, bool, int | None]:
    lines = stdout.splitlines()
    cycles_idx = None
    for i in range(len(lines) - 1, -1, -1):
        if lines[i].startswith("cycles: "):
            cycles_idx = i
            break
    if cycles_idx is None:
        return stdout.strip(), False, None
    pass_idx = cycles_idx - 1
    pass_val = False
    if pass_idx >= 0 and lines[pass_idx].startswith("pass: "):
        pass_val = lines[pass_idx].split(": ", 1)[1].strip().lower() == "true"
    else:
        pass_idx = cycles_idx
    result_lines = lines[:pass_idx]
    if result_lines and result_lines[0].startswith("result: "):
        first = result_lines[0][len("result: "):]
        result_lines = [first] + result_lines[1:]
    result = "\n".join(result_lines)
    try:
        cycles = int(lines[cycles_idx].split(": ", 1)[1].strip())
    except (IndexError, ValueError):
        cycles = None
    return result, pass_val, cycles


def evaluate(expect: dict, returncode: int, result: str, stderr: str, traps: str, cycles: int | None) -> bool:
    if returncode != 0:
        return False
    if "result_equals" in expect and result != str(expect["result_equals"]):
        return False
    contains = expect.get("result_contains", [])
    if isinstance(contains, str):
        contains = [contains]
    if any(str(needle) not in result for needle in contains):
        return False
    not_contains = expect.get("result_not_contains", [])
    if isinstance(not_contains, str):
        not_contains = [not_contains]
    if any(str(needle) in result for needle in not_contains):
        return False
    if expect.get("result_empty") and result != "":
        return False
    if expect.get("result_nonempty") and result == "":
        return False
    if "max_cycles" in expect and cycles is not None and cycles > int(expect["max_cycles"]):
        return False
    for needle in expect.get("require_traps", []):
        if str(needle) not in traps:
            return False
    for needle in expect.get("forbid_traps", []):
        if str(needle) in traps:
            return False
    if not expect:
        if "error" in result.lower() or "unhandled" in stderr.lower():
            return False
    return True


def run_case(case: dict, args: argparse.Namespace, env: dict[str, str], helper: str) -> dict:
    fork = expand(case.get("fork", ""), env)
    volume_root = args.volume_root or env.get("ZACCARD_XCMD_VOLUME_ROOT", "")
    volume_name = args.volume_name or env.get("ZACCARD_XCMD_VOLUME_NAME", "Pyramids")
    base = {
        "external": case["external"],
        "kind": case.get("kind", "XCMD"),
        "source": case.get("source", ""),
        "notes": case.get("notes", ""),
        "blocker": case.get("blocker", ""),
        "expected": case.get("expected", "pass"),
        "result": "",
        "error": "",
        "traps": "",
        "cycles": None,
        "status": "SKIP",
    }
    if not fork or "$" in fork or not Path(fork).is_file():
        base["error"] = f"fork missing: {fork}"
        return base
    if case.get("needs_volume") and (not volume_root or not Path(volume_root).is_dir()):
        base["error"] = "volume root not supplied (use --volume-root or ZACCARD_XCMD_VOLUME_ROOT)"
        return base
    cmd = [
        helper,
        "--fork", fork,
        "--resource", case["external"],
        "--summary",
        "--budget", str(case.get("budget", 8_000_000)),
    ]
    if base["kind"].upper() == "XFCN":
        cmd.append("--function")
    if volume_root:
        cmd += ["--volume-root", volume_root, "--volume-name", volume_name]
    for value in case.get("args", []):
        cmd += ["--arg", str(value)]
    for event in case.get("events", []):
        text = ",".join(str(part) for part in event) if isinstance(event, list) else str(event)
        cmd += ["--event", text]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=case.get("timeout", 20))
    except subprocess.TimeoutExpired:
        base["error"] = "timeout"
        base["status"] = "FAIL" if base["expected"] == "pass" else "BLOCKED"
        return base
    result, _pass, cycles = parse_output(proc.stdout)
    error_lines = [line for line in proc.stderr.splitlines() if not line.startswith("traps: ")]
    trap_lines = [line for line in proc.stderr.splitlines() if line.startswith("traps: ")]
    traps = trap_lines[-1] if trap_lines else ""
    error = "\n".join(error_lines).strip()
    passed = evaluate(case.get("expect", {}), proc.returncode, result, proc.stderr, traps, cycles)
    base.update({
        "result": result,
        "error": error,
        "traps": traps,
        "cycles": cycles,
        "passed": passed,
    })
    if base["expected"] == "blocked":
        base["status"] = "FIXED" if passed else "BLOCKED"
    else:
        base["status"] = "PASS" if passed else "FAIL"
    return base


def render_markdown(rows: list[dict], helper: str) -> str:
    counts: dict[str, int] = {}
    for row in rows:
        counts[row["status"]] = counts.get(row["status"], 0) + 1
    lines = [
        "# XCMD/XFCN compatibility matrix",
        "",
        "Generated by `zaccard/tools/xcmd-matrix.py` from `zaccard/tools/xcmd-matrix-cases.json`.",
        "The helper runs each real 68k external in its sandboxed one-shot mode and the",
        "status is the observed result of the predicates in the case file.",
        "",
        "Summary: " + ", ".join(f"**{k}**: {counts[k]}" for k in sorted(counts)),
        "",
        "| External | Kind | Source | Status | Result / evidence | Notes |",
        "| --- | --- | --- | --- | --- | --- |",
    ]
    def clean(text: str, limit: int = 80) -> str:
        text = text.replace("|", "\\|").replace("\r", "\\r").replace("\n", "\\n")
        if len(text) > limit:
            text = text[:limit - 1] + "…"
        return text
    for row in rows:
        if row["status"] == "SKIP":
            evidence = row.get("error", "skipped")
        elif row["status"] in ("FAIL", "BLOCKED") and row.get("error"):
            evidence = row["error"]
        elif row.get("result"):
            evidence = row["result"]
        elif row.get("error"):
            evidence = row["error"]
        else:
            evidence = "(empty)"
        notes = row.get("notes", "")
        if row["status"] == "BLOCKED" and row.get("blocker"):
            notes = row["blocker"] + (f" — {notes}" if notes else "")
        elif row["status"] == "FIXED" and row.get("blocker"):
            notes = "Previously blocked: " + row["blocker"]
        lines.append(
            f"| `{row['external']}` | {row['kind']} | {clean(row['source'], 40)} | "
            f"**{row['status']}** | {clean(evidence)} | {clean(notes, 100)} |"
        )
    lines += [
        "",
        "Reproduce with:",
        "",
        "```sh",
        "ZACCARD_XCMD_HELPER=/path/to/zacos9-zaccard-xcmd \\",
        "ZACCARD_XCMD_VOLUME_ROOT=/path/to/Pyramids-volume \\",
        "ZACCARD_XCMD_VOLUME_NAME=Pyramids \\",
        "ZACCARD_PYRAMIDS_HOME_FORK=/path/to/Home/.rsrc/Home \\",
        "zaccard/tools/xcmd-matrix.py",
        "```",
        "",
        "Paths to the installed HyperCard library default to",
        "`~/.local/share/zacos9/hypercard2/stacks` and can be overridden with",
        "`ZACCARD_HYPERCARD_STACKS`.",
        "",
        "## Interactive Pyramids checks",
        "",
        "In addition to the one-shot cases above, the live desktop flows were",
        "verified against the real Pyramids volume: `TextWindow` scrolling and",
        "page clicks through synchronous `TrackControl` action procedures;",
        "`ScrollRect` clearing/snapshot behavior; paragraph media icons and red",
        "link words revealing target icons; map/photo slideshow with visible",
        "Prev/Next/Quit icons and working navigation;",
        "glossary popups; Help Back; movie playback and Quit; title-bar close",
        "boxes on TextWindow and movie XCMD windows; scrollbar thumb dragging,",
        "mouse-wheel and focused-window keyboard scrolling; the Escape/ESC quit",
        "dialog and `doMenu Quit`; sending `print` to a text window and cancelling",
        "Qt's print dialog; cross-window navigation preserving the Home",
        "window's state without stale `closeCard` messages; and The Great",
        "Wall's `Click Me` launcher opening directly from a Linux-mounted HFS",
        "CD, playing its logo and showing the Main Menu instead of a blank card.",
    ]
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--helper", default=os.environ.get("ZACCARD_XCMD_HELPER", ""))
    parser.add_argument("--cases", default=str(Path(__file__).with_name("xcmd-matrix-cases.json")))
    parser.add_argument("--volume-root", default="")
    parser.add_argument("--volume-name", default="")
    parser.add_argument("--pyramids-fork", default="")
    parser.add_argument("--markdown", default="")
    parser.add_argument("--json", default="")
    args = parser.parse_args()

    helper = args.helper or shutil.which("zacos9-zaccard-xcmd") or ""
    if not helper or not Path(helper).is_file():
        print("xcmd-matrix: helper not found; pass --helper or set ZACCARD_XCMD_HELPER", file=sys.stderr)
        return 2
    env = dict(os.environ)
    env.setdefault("ZACCARD_HYPERCARD_STACKS", DEFAULT_STACKS)
    if args.pyramids_fork:
        env["ZACCARD_PYRAMIDS_HOME_FORK"] = args.pyramids_fork
    if args.volume_root:
        env["ZACCARD_XCMD_VOLUME_ROOT"] = args.volume_root
    if args.volume_name:
        env["ZACCARD_XCMD_VOLUME_NAME"] = args.volume_name
    if "ZACCARD_PYRAMIDS_HOME_FORK" not in env and env.get("ZACCARD_XCMD_TEST_STACK"):
        stack = Path(env["ZACCARD_XCMD_TEST_STACK"])
        candidate = stack.parent / ".rsrc" / stack.name
        if candidate.is_file():
            env["ZACCARD_PYRAMIDS_HOME_FORK"] = str(candidate)

    data = json.loads(Path(args.cases).read_text(encoding="utf-8"))
    rows = [run_case(case, args, env, helper) for case in data["cases"]]
    markdown = render_markdown(rows, helper)
    if args.markdown:
        Path(args.markdown).write_text(markdown, encoding="utf-8")
    else:
        sys.stdout.write(markdown)
    if args.json:
        Path(args.json).write_text(json.dumps(rows, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    failures = [row for row in rows if row["status"] == "FAIL"]
    for row in failures:
        print(f"FAIL {row['external']}: {row.get('error') or row.get('result')}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
