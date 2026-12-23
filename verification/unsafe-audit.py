#!/usr/bin/env python3
"""Audit migrated C sources/headers against strict -fbounds-safety allowlist."""

import json
import os
import re
import sys

SCOPED_FILES = [
    "strbuffer.c",
    "strbuffer.h",
    "utf.c",
    "utf.h",
    "memory.c",
    "strconv.c",
    "error.c",
    "jansson.h",
    "jansson_private.h",
    "jansson_config.h",
    "hashtable.h",
]

FORBIDDEN_TOKENS = [
    "__unsafe_forge_bidi_indexable",
    "__unsafe_forge_single",
    "__unsafe_forge_null_terminated",
    "__unsafe_null_terminated_to_indexable",
    "__unsafe_terminated_by_to_indexable",
    "__unsafe_terminated_by_from_indexable",
]

FORBIDDEN_BUILD_PATTERNS = [
    (r"#\s*pragma\s+(?:clang|GCC)\s+diagnostic\s+ignored", "diagnostic ignored pragma"),
    (r"(?:^|\s)-Wno-[A-Za-z0-9_-]+", "-Wno- warning suppression flag"),
    (r"(?:^|\s)-fno-bounds-safety\b", "-fno-bounds-safety flag"),
    (r"-fbounds-safety-soft-traps", "-fbounds-safety-soft-traps flag"),
]


def strip_comments_and_strings(src: str) -> str:
    """Replace comments and string/char literals with spaces while preserving newlines."""
    out = []
    i = 0
    n = len(src)
    while i < n:
        ch = src[i]
        # Line comment
        if ch == "/" and i + 1 < n and src[i + 1] == "/":
            while i < n and src[i] != "\n":
                out.append(" ")
                i += 1
        # Block comment
        elif ch == "/" and i + 1 < n and src[i + 1] == "*":
            out.append("  ")
            i += 2
            while i < n and not (src[i] == "*" and i + 1 < n and src[i + 1] == "/"):
                out.append("\n" if src[i] == "\n" else " ")
                i += 1
            if i < n:
                out.append("  ")
                i += 2
        # String or char literal
        elif ch in ('"', "'"):
            quote = ch
            out.append(" ")
            i += 1
            while i < n and src[i] != quote:
                if src[i] == "\\" and i + 1 < n:
                    out.append("\n" if src[i + 1] == "\n" else "  ")
                    i += 2
                else:
                    out.append("\n" if src[i] == "\n" else " ")
                    i += 1
            if i < n:
                out.append(" ")
                i += 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def split_call_args(text: str, open_paren_idx: int):
    """Return (args_list, close_paren_idx) starting at '('."""
    depth = 0
    args = []
    cur = []
    i = open_paren_idx
    n = len(text)
    while i < n:
        c = text[i]
        if c == "(":
            depth += 1
            if depth > 1:
                cur.append(c)
        elif c == ")":
            depth -= 1
            if depth == 0:
                arg_str = "".join(cur).strip()
                if arg_str:
                    args.append(arg_str)
                return args, i
            cur.append(c)
        elif c == "," and depth == 1:
            args.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    return None, -1


def line_of(text: str, idx: int) -> int:
    return text.count("\n", 0, idx) + 1


def extract_enclosing_declaration(code: str, idx: int) -> str:
    """Extract normalized C declaration/header statement enclosing idx (from ;/}/# to ;/{)."""
    start = idx
    while start > 0:
        prev = code[start - 1]
        if prev in (";", "}", "{"):
            break
        if prev == "\n":
            # Stop if the preceding line is a preprocessor directive
            line_start = code.rfind("\n", 0, start - 1) + 1
            if code[line_start:start - 1].lstrip().startswith("#"):
                break
        start -= 1

    end = idx
    n = len(code)
    while end < n:
        ch = code[end]
        if ch in (";", "{"):
            end += 1
            break
        end += 1

    return re.sub(r"\s+", " ", code[start:end]).strip()


def audit_directory(target_dir: str):
    violations = []
    allowlisted_hits = []

    # 1. Check any build/make/cmake/shell files that may exist in target_dir
    for root, _, files in os.walk(target_dir):
        for fname in files:
            if fname.endswith((".c", ".h", ".sh", ".mk", ".txt")) or fname == "Makefile":
                fpath = os.path.join(root, fname)
                rel = os.path.relpath(fpath, target_dir)
                with open(fpath, "r", encoding="utf-8", errors="replace") as f:
                    raw = f.read()
                for pat, desc in FORBIDDEN_BUILD_PATTERNS:
                    for m in re.finditer(pat, raw, flags=re.MULTILINE):
                        violations.append({
                            "file": rel,
                            "line": line_of(raw, m.start()),
                            "kind": "forbidden_flag_or_pragma",
                            "detail": f"{desc}: {m.group(0).strip()}",
                        })

    # 2. Audit all scoped C and header files
    for fname in SCOPED_FILES:
        fpath = os.path.join(target_dir, fname)
        if not os.path.isfile(fpath):
            continue
        with open(fpath, "r", encoding="utf-8") as f:
            raw = f.read()
        code = strip_comments_and_strings(raw)
        lines = code.splitlines()

        # Forbidden wide pointers in header files
        if fname.endswith(".h"):
            for wide_tok in ("__bidi_indexable", "__indexable"):
                for m in re.finditer(r"\b" + wide_tok + r"\b", code):
                    violations.append({
                        "file": fname,
                        "line": line_of(code, m.start()),
                        "kind": "abi_breaking_header_attr",
                        "detail": f"{wide_tok} is forbidden in headers",
                    })

        # Forbidden unsafe intrinsics
        for tok in FORBIDDEN_TOKENS:
            for m in re.finditer(r"\b" + tok + r"\b", code):
                violations.append({
                    "file": fname,
                    "line": line_of(code, m.start()),
                    "kind": "forbidden_unsafe_intrinsic",
                    "detail": tok,
                })

        # __unsafe_null_terminated_from_indexable: only 2-arg O(1) form allowed in strbuffer.c / memory.c
        for m in re.finditer(r"\b__unsafe_null_terminated_from_indexable\s*\(", code):
            open_idx = m.end() - 1
            args, _ = split_call_args(code, open_idx)
            ln = line_of(code, m.start())
            if args is None or len(args) != 2 or fname not in ("strbuffer.c", "memory.c"):
                violations.append({
                    "file": fname,
                    "line": ln,
                    "kind": "unapproved_null_terminated_from_indexable",
                    "detail": f"Expected 2-arg O(1) form in strbuffer.c/memory.c, got args={args}",
                })
            else:
                allowlisted_hits.append({
                    "file": fname,
                    "line": ln,
                    "kind": "allowlisted_o1_terminator_conversion",
                })

        # __unsafe_indexable allowlist checks (evaluated over full C declaration)
        for m in re.finditer(r"\b__unsafe_indexable\b", code):
            ln = line_of(code, m.start())
            line_text = lines[ln - 1] if 0 < ln <= len(lines) else ""
            decl = extract_enclosing_declaration(code, m.start())
            unsafe_count = len(re.findall(r"\b__unsafe_indexable\b", decl))

            allowed = False
            reason = None
            if fname == "jansson.h" and unsafe_count == 1 and re.match(
                r"^typedef\s+.*\b(?:json_realloc_t|json_free_t)\b.*;$", decl
            ):
                if re.search(r"void\s*\*\s*__unsafe_indexable\b", decl):
                    allowed = True
                    reason = "allocator_callback_void_ptr"
            elif fname == "jansson_private.h" and unsafe_count == 1 and re.match(
                r"^void\s+jsonp_free\s*\(\s*void\s*\*\s*__unsafe_indexable\b[^;]*\)\s*;$",
                decl,
            ):
                allowed = True
                reason = "jsonp_free_void_ptr"
            elif fname == "memory.c" and unsafe_count == 1 and re.match(
                r"^void\s+jsonp_free\s*\(\s*void\s*\*\s*__unsafe_indexable\b[^;{]*\)\s*\{$",
                decl,
            ):
                allowed = True
                reason = "jsonp_free_void_ptr"
            elif fname == "utf.h" and unsafe_count == 1 and re.match(
                r"^(?:__ptrcheck_unavailable_r\s*\(\s*utf8_iterate_safe\s*\)\s+)?const\s+char\s*\*\s*__unsafe_indexable\s+utf8_iterate\s*\([^;]*\)(?:\s*__ptrcheck_unavailable_r\s*\(\s*utf8_iterate_safe\s*\))?\s*;$",
                decl,
            ) and "__ptrcheck_unavailable_r" in decl:
                allowed = True
                reason = "legacy_shim_with_ptrcheck_unavailable_r"
            elif fname == "utf.c" and unsafe_count == 1 and re.match(
                r"^const\s+char\s*\*\s*__unsafe_indexable\s+utf8_iterate\s*\([^;{]*\)\s*\{$",
                decl,
            ):
                allowed = True
                reason = "legacy_shim_utf8_iterate_impl"

            if allowed:
                allowlisted_hits.append({"file": fname, "line": ln, "kind": reason})
            else:
                violations.append({
                    "file": fname,
                    "line": ln,
                    "kind": "unapproved_unsafe_indexable",
                    "detail": line_text.strip(),
                })

    return {
        "passed": len(violations) == 0,
        "violation_count": len(violations),
        "allowlisted_count": len(allowlisted_hits),
        "violations": violations,
        "allowlisted": allowlisted_hits,
    }


def main():
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <target_dir>", file=sys.stderr)
        sys.exit(2)
    target_dir = os.path.abspath(sys.argv[1])
    report = audit_directory(target_dir)
    print(json.dumps(report, indent=2))
    if not report["passed"]:
        sys.exit(1)


if __name__ == "__main__":
    main()
