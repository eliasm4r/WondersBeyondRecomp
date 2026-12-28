"""Prints the translated functions tests/switch_matrix_test.cpp compares with, from the folder of generated code."""
import re
import sys
from pathlib import Path

WANTED = "802a2300 802a2340 802a2410 802a22d0 802a2e90 8027d3a0 8027d640 8027d5e0 802ab300 802a86d0".split()
for path in sorted(Path(sys.argv[1]).glob("*.cpp")):
    for match in re.finditer(r"^void f_([0-9a-f]{8})\(wp::Cpu& c\) \{\n.*?^\}\n", path.read_text(), re.M | re.S):
        if match[1] in WANTED:
            print(match[0])
