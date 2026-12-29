#!/usr/bin/env python3
"""Extract the current upstream OpenGL shaders for the Switch diagnostic."""

import pathlib
import re
import sys


def main():
    source = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
    names = ("kFullscreenVertex", "kPresentFragment", "kTevVertex", "kTevFragment")
    output = ["// Generated from engine/src/gpu/gx_render_gl.cpp; do not edit.\n"]
    for name in names:
        match = re.search(rf'const char\* {name} = R"GLSL\((.*?)\)GLSL";', source, re.DOTALL)
        if not match:
            raise SystemExit(f"Could not find {name}")
        output.append(f'static const char* {name} = R"WP_SHADER({match.group(1)})WP_SHADER";\n')

    for macro, variable in (("WP_GL_FUNCTIONS", "kRequiredFunctions"), ("WP_GL_RUN_FUNCTIONS", "kRunFunctions")):
        match = re.search(rf"#define {macro}\(X\)(.*?)(?=\n\n)", source, re.DOTALL)
        if not match:
            raise SystemExit(f"Could not find {macro}")
        names = re.findall(r"X\((\w+)\)", match.group(1))
        if not names:
            raise SystemExit(f"No functions found in {macro}")
        output.append(f"static const char* {variable}[] = {{\n")
        output.extend(f'    "gl{name}",\n' for name in names)
        output.append("};\n")

    pathlib.Path(sys.argv[2]).write_text("".join(output), encoding="utf-8")


if __name__ == "__main__":
    main()
