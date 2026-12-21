#!/usr/bin/env python3
"""Runs the kernel levels: eight problems each, on the committed C and on every planted defect.

A level is calibrated when each planted defect fails all of its problems. It is solved when it is calibrated and the
committed C passes all of its problems under ASan and UBSan. Exits 1 unless every level is solved.

    lake env lean --run Vectors.lean OUT      (in fdbserver/codegraph/lean)
    contrib/codegraph/frontier/kernels.py OUT
"""

import concurrent.futures
import os
import pathlib
import subprocess
import sys

ROLE = pathlib.Path(__file__).resolve().parents[3] / "fdbserver" / "codegraph"
FLAGS = "-std=c11 -O1 -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all".split()


def successes(level, source, name, problems):
    """How many of the level's problems `source` passes. Exit 1 is a wrong result; anything else is an error."""
    binary = level / name
    subprocess.run(
        [os.environ.get("CC", "cc"), *FLAGS, f"-I{ROLE}/include/fdbserver/codegraph", level / "check.c", source, "-o", binary],
        check=True,
    )
    passed = 0
    for problem in range(problems):
        run = subprocess.run([binary, str(problem)], capture_output=True, text=True)
        if run.returncode not in (0, 1) or run.stderr:
            print(f"{level.name} {name}, problem {problem}: exit {run.returncode}\n{run.stderr}")
        passed += run.returncode == 0
    return passed


def main():
    levels = sorted(p.parent for p in pathlib.Path(sys.argv[1]).glob("*/level.txt"))
    solved = bool(levels)
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for level in levels:
            count, *defects = (level / "level.txt").read_text().splitlines()
            problems = int(count)
            real = pool.submit(successes, level, ROLE / f"{level.name}.c", "real", problems)
            planted = [
                pool.submit(successes, level, level / f"defect_{i}.c", f"defect_{i}", problems)
                for i in range(len(defects))
            ]
            calibrated = problems == 8 and bool(defects)
            for name, run in zip(defects, planted):
                found = problems - run.result()
                calibrated &= found == problems
                print(f"{level.name}: defect found {found}/{problems}: {name}")
            passed = real.result()
            regret = (1 if passed else 0) - passed / problems
            print(f"{level.name}: passed {passed}/{problems}, regret {regret:g}, calibrated {calibrated}")
            solved &= calibrated and passed == problems
    print("every level is solved" if solved else "NOT every level is solved")
    return 0 if solved else 1


if __name__ == "__main__":
    sys.exit(main())
