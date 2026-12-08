#!/usr/bin/env python3
"""Check CELS 1.0 Cel.State.watch spelling, CELS_NO_SERVICE_DSL embedding, and rejection of retired spellings."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--include", required=True)
    parser.add_argument("--msvc", action="store_true")
    args = parser.parse_args()

    prefix = "#include <cels/cels.h>\ntypedef struct Settings { int value; } Settings;\n"
    probes = {
        "valid": (
            "const Settings *Watch(const Settings *settings) { return Cel.State.watch(settings); }\n",
            True,
            "",
        ),
        "embedding": (
            "#undef Cel\n#define CELS_NO_SERVICE_DSL\n"
            "const void *Watch(const Settings *settings) { return CelsApiV1()->State.watch(settings); }\n",
            True,
            "",
        ),
        "stdlib_exit_coexistence": (
            "#include <stdlib.h>\n"
            "void CleanExitCheck(int flag) { if (flag == 42) { exit(0); } }\n",
            True,
            "",
        ),
        "retired_pascal_watch": (
            "const Settings *Watch(const Settings *settings) { return Cel.State.Watch(settings); }\n",
            False,
            "Watch",
        ),
        "retired_api_pascal_watch": (
            "const void *Watch(const Settings *settings) { return CelsApiV1()->State.Watch(settings); }\n",
            False,
            "Watch",
        ),
        "retired_pointer_watch": (
            "void Watch(const Settings *settings) { (void)cel_watch_state(settings); }\n",
            False,
            "cel_watch",
        ),
        "retired_name": (
            "void Watch(const Settings *settings) { (void)cel_watch(settings); }\n",
            False,
            "cel_watch",
        ),
        "retired_type_lookup": (
            "void Watch(void) { (void)cel_watch_state(Settings); }\n",
            False,
            "cel_watch",
        ),
        "retired_keyed_watch": (
            "void Watch(void) { (void)cel_watch_state(Settings, 1); }\n",
            False,
            "cel_watch",
        ),
        "retired_session_watch": (
            "void Watch(CelSession *session) { (void)cel_watch_state(session, Settings, 1); }\n",
            False,
            "cel_watch",
        ),
    }

    flags = (
        ["/nologo", "/std:c11", "/WX", "/Zs", f"/I{args.include}"]
        if args.msvc
        else [
            "-std=c99",
            "-D_POSIX_C_SOURCE=200809L",
            "-Wall",
            "-Wextra",
            "-Wpedantic",
            "-Wvla",
            "-Werror",
            "-fsyntax-only",
            "-I",
            args.include,
        ]
    )

    with tempfile.TemporaryDirectory(prefix="cels-watch-compile-") as directory:
        for name, (body, should_compile, expected_token) in probes.items():
            source = Path(directory) / f"{name}.c"
            source.write_text(prefix + body, encoding="utf-8")
            result = subprocess.run(
                [args.compiler, *flags, str(source)],
                text=True,
                capture_output=True,
                timeout=30,
                check=False,
            )
            if (result.returncode == 0) != should_compile:
                raise RuntimeError(
                    f"{name}: unexpected compiler result\n{result.stdout}{result.stderr}"
                )
            if not should_compile and expected_token not in (result.stdout + result.stderr):
                raise RuntimeError(
                    f"{name}: rejection did not identify '{expected_token}'\n{result.stdout}{result.stderr}"
                )

    with tempfile.TemporaryDirectory(prefix="cels-service-compile-") as directory:
        for name, source, valid, expected_token in (
            (
                "immutable",
                "#include <cels/api.h>\nvoid Invalid(void) { Cel.State.watch = 0; }\n",
                False,
                "watch",
            ),
            (
                "embed_header",
                "#define CELS_NO_SERVICE_DSL\n#include <cels/api.h>\n"
                "#ifdef Cel\n#error Cel must be supplied by the embedding framework\n#endif\n"
                "const void *Watch(const void *p) { return CelsApiV1()->State.watch(p); }\n",
                True,
                "",
            ),
        ):
            path = Path(directory) / f"{name}.c"
            path.write_text(source, encoding="utf-8")
            result = subprocess.run(
                [args.compiler, *flags, str(path)],
                text=True,
                capture_output=True,
                timeout=30,
                check=False,
            )
            if (result.returncode == 0) != valid:
                raise RuntimeError(
                    f"{name}: unexpected compiler result\n{result.stdout}{result.stderr}"
                )
            if not valid and expected_token not in (result.stdout + result.stderr):
                raise RuntimeError(
                    f"{name}: wrong rejection reason\n{result.stdout}{result.stderr}"
                )

    print("State watch: valid C99 Cel.State.watch, CELS_NO_SERVICE_DSL, retired Watch, and 5 retired cel_watch* spellings checked.")


if __name__ == "__main__":
    main()
