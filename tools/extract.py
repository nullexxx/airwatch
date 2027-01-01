#!/usr/bin/env python3
"""Copies functions and structs out of a sketch, for a test on a PC of the code
the board really runs (what is not in a header of its own).

  extract.py airwatch_v2/airwatch_v2.ino "struct GpsState {" "static int nmeaHex(" > gps_code.inc

Each argument is how the block's first line begins; the block ends at the first
line that begins with "}". One that is missing, or there twice, is an error: a
renamed function must fail the test, not drop out of it. A line to copy as it is
(a constant, a variable) ends in ";"."""
import sys


def block(lines, start):
    at = [i for i, l in enumerate(lines) if l.startswith(start) and (start.endswith(";") or not l.rstrip().endswith(");"))]
    if len(at) != 1:
        sys.exit(f"extract.py: {len(at)} lines begin with {start!r}, there should be one")
    i = at[0]
    if lines[i].split("//")[0].rstrip().endswith((";", "}")):
        return lines[i:i + 1]
    for j in range(i + 1, len(lines)):
        if lines[j].startswith("}"):
            return lines[i:j + 1]
    sys.exit(f"extract.py: no end for {start!r}")


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        lines = f.read().split("\n")
    for start in sys.argv[2:]:
        print("\n".join(block(lines, start)) + "\n")


if __name__ == "__main__":
    main()
