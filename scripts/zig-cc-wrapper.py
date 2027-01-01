#!/usr/bin/env python3
"""Wrapper para usar zig 0.17 como compilador C/C++ en builds cruzados
a Windows (x86_64 y x86). (ar/ranlib se manejan con scripts/zig-ar.sh y
scripts/zig-ranlib.sh, porque zig ar no acepta -target y CMake no
acepta listas en CMAKE_AR.)

zig rechaza algunas banderas que CMake/SDL2 inyectan; esta capa las
sanea antes de ejecutar zig:
- elimina tokens ``$<1:...>`` (genex) dentro de ficheros ``@rsp``;
- elimina ``-Wl,--undefined=*`` / ``--undefined=*`` (lo pone la interfaz
  de SDL2main), tanto en argv como dentro de los ``@rsp``;
- reemplaza ``-mtune=generic`` (lo pone el CMake del proyecto en 32-bit)
  por el CPU correspondiente al target (``i686`` para x86, ``x86-64``
  para x86_64), porque zig 0.17 no conoce el CPU ``generic``.

Uso: zig-cc-wrapper.py <cc|c++> <target> [args...]
"""

import os
import sys
import tempfile


def _default_zig():
    # Preferir el zig 0.17.0 patcheado para Windows 7 del repo (build/zig-0.17.0).
    # scripts/zig-cc-wrapper.py -> repo root es ../..
    repo_zig = os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "build", "zig-0.17.0", "ziglang", "zig",
    )
    if os.path.isfile(repo_zig):
        return repo_zig
    return os.path.expanduser(
        "~/.local/lib/python3.11/site-packages/ziglang/zig"
    )


ZIG = os.environ.get("ZIG_BIN") or _default_zig()


def sanitize_token(tok, target):
    if "$<1:" in tok:
        return None
    if tok.startswith("-Wl,--undefined=") or tok.startswith("--undefined="):
        return None
    if tok == "-mtune=generic":
        if target.startswith("x86_64"):
            return "-mtune=x86-64"
        return "-mtune=i686"
    return tok


def sanitize_rsp(path, target):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            toks = f.read().split()
    except OSError:
        return path, []
    kept = []
    changed = False
    for t in toks:
        r = sanitize_token(t, target)
        if r is None:
            changed = True
            continue
        if r != t:
            changed = True
        kept.append(r)
    if not changed:
        return path, kept
    fd, tmp = tempfile.mkstemp(suffix=".rsp", prefix="zig-")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write("\n".join(kept))
    return tmp, kept


def main():
    if len(sys.argv) < 3:
        sys.stderr.write(
            "usage: zig-cc-wrapper.py <cc|c++> <target> [args...]\n"
        )
        return 2
    tool = sys.argv[1]
    if tool not in ("cc", "c++"):
        sys.stderr.write("zig-cc-wrapper.py solo maneja cc/c++\n")
        return 2
    target = sys.argv[2]
    args = sys.argv[3:]

    new_args = []
    for a in args:
        if a.startswith("@"):
            rp, _ = sanitize_rsp(a[1:], target)
            new_args.append("@" + rp)
        else:
            r = sanitize_token(a, target)
            if r is not None:
                new_args.append(r)

    zig_sub = "cc" if tool == "cc" else "c++"
    cmd = [ZIG, zig_sub, "-target", target] + new_args
    os.execv(ZIG, cmd)


if __name__ == "__main__":
    main()
