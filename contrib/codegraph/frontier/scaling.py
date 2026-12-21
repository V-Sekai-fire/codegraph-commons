#!/usr/bin/env python3
"""Runs the scaling levels in simulation: scaling.py FDBSERVER [LEVEL...]

Each level runs on eight seeds, twice each. A problem is solved when both runs pass and end in the same state. Each level
then runs on the same seeds with one protection turned off, and the workload must report a failure on all eight.
Set JOBS for how many simulations run at once, and KEEP to a folder that receives the logs of runs that surprise.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SEEDS = range(1, 9)
KNOBS = {
    "code_graph_enabled": "true",
    "code_graph_servers_min": "2",
    "code_graph_servers_max": "5",
    "code_graph_indexers_min": "2",
    "code_graph_indexers_max": "2",
    "code_graph_server_load_high": "40",
    "code_graph_server_load_low": "15",
    "code_graph_shrink_seconds": "5.0",
}
# One server and one indexer, as the defaults have it.
STEADY = {"code_graph_enabled": "true"}
# The knob that turns off what the level tests.
CONTROLS = {
    "steady": {"code_graph_enabled": "false"},
    "grow": {"code_graph_server_load_high": "1000000", "code_graph_server_load_low": "1"},
    "shrink": {"code_graph_shrink_seconds": "100000.0"},
    "lose_server": {"code_graph_worker_dead_seconds": "100000.0"},
    "lose_indexer": {"code_graph_worker_dead_seconds": "100000.0"},
    "lose_manager": {"code_graph_grace_seconds": "0.0"},
    "lose_controller": {"code_graph_grace_seconds": "0.0"},
}
FAILURE = re.compile(r'Type="(CodeGraphScaling(?:TimedOut|Unanswered|WrongAnswer|Needless))"([^/]*)')


def test_file(level, knobs):
    # Without generateFearless = false, some seeds draw two regions, which one datacenter cannot hold.
    lines = ["[configuration]", "datacenters = 1", "generateFearless = false", "machineCount = 8", "", "[[knobs]]"]
    lines += [f"{name} = {value}" for name, value in knobs.items()]
    # The levels make their own failures. The tester would otherwise add random ones, which kill machines at any time.
    lines += ["", "[[test]]", "testTitle = 'CodeGraphScaling'", "runFailureWorkloads = false", ""]
    lines += ["    [[test.workload]]"]
    lines += ["    testName = 'CodeGraphScaling'", f"    level = '{level}'", ""]
    return "\n".join(lines)


def simulate(server, folder, level, knobs, seed):
    """Returns (final state, None) or (None, what failed)."""
    folder.mkdir(parents=True)
    (folder / "test.toml").write_text(test_file(level, knobs))
    command = [server, "-r", "simulation", "-f", "test.toml", "-s", str(seed), "-b", "on"]
    try:
        run = subprocess.run(command, cwd=folder, capture_output=True, text=True, timeout=600)
    except subprocess.TimeoutExpired:
        return None, "no result after 600 seconds"
    unseed = re.search(r"Unseed: (\d+)", run.stdout)
    if run.returncode == 0 and unseed and " 0 tests failed" in run.stdout:
        return unseed.group(1), None
    for trace in sorted(folder.glob("trace*.xml")):
        found = FAILURE.search(trace.read_text(errors="replace"))
        if found:
            return None, found.group(1) + found.group(2)[:160]
    return None, f"exit {run.returncode}: {(run.stdout + run.stderr).strip()[-200:]}"


def play(server, work, level, seed, is_control):
    """Returns what went wrong, or None when the problem is solved or the control caught."""
    knobs = (STEADY if level == "steady" else KNOBS) | (CONTROLS[level] if is_control else {})
    base = work / f"{level}{'-control' if is_control else ''}-{seed}"
    turns = 1 if is_control else 2
    results = [simulate(server, base / str(turn), level, knobs, seed) for turn in range(turns)]
    failures = [failure for _, failure in results if failure]
    if is_control:
        surprise = None if failures and failures[0].startswith("CodeGraphScaling") else failures or "passed"
    elif failures:
        surprise = failures[0]
    else:
        surprise = None if results[0] == results[1] else f"the runs differ: {results}"
    if surprise and os.environ.get("KEEP"):
        shutil.copytree(base, Path(os.environ["KEEP"]) / base.name, dirs_exist_ok=True)
    shutil.rmtree(base)
    return surprise


def main():
    server = str(Path(sys.argv[1]).resolve())
    levels = sys.argv[2:] or list(CONTROLS)
    problems = [(level, seed, control) for level in levels for control in (False, True) for seed in SEEDS]
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as pool:
        surprises = list(pool.map(lambda problem: play(server, Path(folder), *problem), problems))
    failed = False
    for level in levels:
        for control, label in ((False, "solved"), (True, "control caught")):
            lane = [(seed, s) for (l, seed, c), s in zip(problems, surprises) if l == level and c == control]
            wrong = [(seed, s) for seed, s in lane if s]
            print(f"{level}: {label} {len(lane) - len(wrong)}/{len(lane)}")
            for seed, surprise in wrong:
                failed = True
                print(f"  seed {seed}: {surprise}")
    return failed


if __name__ == "__main__":
    sys.exit(main())
