"""Flags STL types in headers that other modules see.

STL must not cross module (DLL) boundaries, see CLAUDE.md. This scans the public headers of
the selected modules plus every Common/Math header they pull in, and reports each std:: use
that is not on the safe list. Headers listed in abi_allowlist.txt are skipped: classes that
other modules only reach through a pointer and exported out of line methods (they may keep
private STL members), and header only code that compiles into its user. Includes of an
allowlisted header are not followed.

    python Tools/check_abi_headers.py                    # all modules
    python Tools/check_abi_headers.py --module Gfx       # just Gfx (and what it includes)
"""

import argparse
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "Source"
ALLOWLIST = Path(__file__).resolve().parent / "abi_allowlist.txt"

MODULE_PUBLIC_DIRS = {
    "Gfx": SOURCE / "Gfx" / "inc",
    "Renderer": SOURCE / "Renderer" / "inc",
    "Animation": SOURCE / "Animation" / "inc",
    "Scene": SOURCE / "Scene" / "inc",
    "AssetLoader": SOURCE / "AssetLoader" / "inc",
    "PathTracer": SOURCE / "PathTracer" / "inc",
    "RealtimeRenderer": SOURCE / "RealtimeRenderer" / "inc",
}
INCLUDE_ROOTS = [d for d in MODULE_PUBLIC_DIRS.values()] + [SOURCE / "Common" / "inc", SOURCE / "Renderer" / "shaders" / "sharedIncludes"]

SAFE_STD = {
    "min", "max", "clamp", "abs", "move", "forward", "swap", "numeric_limits", "enable_if", "enable_if_t",
    "is_same", "is_same_v", "is_trivially_copyable", "is_trivially_copyable_v", "is_integral", "is_integral_v",
    "is_enum", "is_enum_v", "underlying_type", "underlying_type_t", "decay", "decay_t", "remove_reference",
    "remove_reference_t", "is_pointer", "is_pointer_v", "is_scalar", "is_scalar_v",
    "is_member_pointer", "is_member_pointer_v", "integral_constant", "true_type", "false_type",
    "size_t", "nullptr_t", "max_align_t", "initializer_list", "is_trivially_destructible", "is_trivially_destructible_v",
    "conditional", "conditional_t", "memory_order_relaxed", "memory_order_acquire", "memory_order_release",
}

STD_RE = re.compile(r"\bstd::(\w+)")
STL_INCLUDE_RE = re.compile(r"#include\s*<(vector|string|unordered_map|map|set|unordered_set|deque|list|array|memory|functional|mutex|shared_mutex|thread|atomic|condition_variable|tuple|optional|variant|sstream|iostream)>")
INCLUDE_RE = re.compile(r'#include\s*[<"]([^>"]+)[>"]')


def load_allowlist():
    entries = set()
    if ALLOWLIST.exists():
        for line in ALLOWLIST.read_text(encoding="utf-8").splitlines():
            line = line.split("#", 1)[0].strip()
            if line:
                entries.add(line.replace("\\", "/"))
    return entries


def resolve(include, including_file):
    candidate = including_file.parent / include
    if candidate.exists():
        return candidate.resolve()
    for root in INCLUDE_ROOTS:
        candidate = root / include
        if candidate.exists():
            return candidate.resolve()
    return None


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--module", action="append", choices=sorted(MODULE_PUBLIC_DIRS), help="module(s) to check, default all")
    parser.add_argument("--list", action="store_true", help="print every header that was checked")
    args = parser.parse_args()

    allow = load_allowlist()
    modules = args.module or sorted(MODULE_PUBLIC_DIRS)

    pending = []
    for m in modules:
        pending += sorted(p.resolve() for p in MODULE_PUBLIC_DIRS[m].rglob("*") if p.suffix in (".h", ".inl"))

    seen = set()
    violations = []
    while pending:
        header = pending.pop()
        if header in seen:
            continue
        seen.add(header)
        rel = header.relative_to(REPO).as_posix()
        text = strip_comments(header.read_text(encoding="utf-8", errors="replace"))

        if rel in allow or any(a.endswith("/") and rel.startswith(a) for a in allow):
            #includes of an allowlisted header only serve its private members
            continue

        for inc in INCLUDE_RE.findall(text):
            target = resolve(inc, header)
            if target is not None and SOURCE in target.parents and "inc_private" not in target.parts:
                pending.append(target)
        for lineno, line in enumerate(text.splitlines(), 1):
            for name in STD_RE.findall(line):
                if name not in SAFE_STD:
                    violations.append((rel, lineno, f"std::{name}"))
            m = STL_INCLUDE_RE.search(line)
            if m:
                violations.append((rel, lineno, f"<{m.group(1)}>"))

    if args.list:
        for header in sorted(seen):
            print(header.relative_to(REPO).as_posix())
    for rel, lineno, what in violations:
        print(f"{rel}:{lineno}: {what}")
    files = len({v[0] for v in violations})
    print(f"\n{len(seen)} headers checked, {len(violations)} STL uses in {files} headers" if violations else f"{len(seen)} headers checked, no STL at module boundaries")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
