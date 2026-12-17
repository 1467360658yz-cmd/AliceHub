#!/usr/bin/env python3
"""Generate a pure-C, zero-libffi WASM32 HLL dispatcher for xsystem4.

Parses all xsystem4/src/hll/*.c files (and headers/sources for referenced C
functions) to determine the exact wasm32 ABI signature of every HLL-exported,
overloaded, and static_library_replace() target C function.

Emits a C include file (wasm_hll_dispatch.inc) containing:
  1. Sorted table wasm_hll_c_sigs[] mapping "LibKey.FuncName" -> uint32_t c_sig
     for every fixed HLL_EXPORT (and single-signature replaced export), so
     link_static_library() always invokes the exact C-compiled wasm32 type and
     never triggers a WebAssembly call_indirect signature mismatch trap.
  2. wasm_hll_lookup_c_sig(lib_name, func_name, out_sig) binary search helper.
  3. wasm_hll_invoke(fn, c_sig, ain_ret_kind, wargs, r_buf) switch dispatcher
     covering every distinct wasm32 signature found across all HLL files plus
     common 0-8 arg fallback signatures.
"""

from __future__ import annotations

import argparse
import glob
import os
import re
import sys
from collections import defaultdict
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple

# Return kind encoding (2 bits at bits 30..31)
WASM_RET_VOID = 0
WASM_RET_I32 = 1
WASM_RET_F32 = 2
WASM_RET_I64 = 3

MAX_WASM_HLL_ARGS = 25

RET_NAMES = {
    WASM_RET_VOID: "V",
    WASM_RET_I32: "I",
    WASM_RET_F32: "F",
    WASM_RET_I64: "L",
}

# Standard C library / math functions that HLL files may directly export or return from resolvers.
STDLIB_SIGS: Dict[str, Tuple[int, Tuple[str, ...]]] = {
    "abs": (WASM_RET_I32, ("I",)),
    "labs": (WASM_RET_I32, ("I",)),
    "fabsf": (WASM_RET_F32, ("F",)),
    "sinf": (WASM_RET_F32, ("F",)),
    "cosf": (WASM_RET_F32, ("F",)),
    "tanf": (WASM_RET_F32, ("F",)),
    "asinf": (WASM_RET_F32, ("F",)),
    "acosf": (WASM_RET_F32, ("F",)),
    "atanf": (WASM_RET_F32, ("F",)),
    "atan2f": (WASM_RET_F32, ("F", "F")),
    "sqrtf": (WASM_RET_F32, ("F",)),
    "powf": (WASM_RET_F32, ("F", "F")),
    "logf": (WASM_RET_F32, ("F",)),
    "log10f": (WASM_RET_F32, ("F",)),
    "expf": (WASM_RET_F32, ("F",)),
    "floorf": (WASM_RET_F32, ("F",)),
    "ceilf": (WASM_RET_F32, ("F",)),
    "roundf": (WASM_RET_F32, ("F",)),
    "truncf": (WASM_RET_F32, ("F",)),
    "fmodf": (WASM_RET_F32, ("F", "F")),
    "hypotf": (WASM_RET_F32, ("F", "F")),
    "rand": (WASM_RET_I32, ()),
    "srand": (WASM_RET_VOID, ("I",)),
}

C_KEYWORDS = {
    "if", "else", "for", "while", "do", "switch", "case", "default", "return",
    "sizeof", "typeof", "__typeof__", "_Alignof", "alignof", "_Static_assert",
    "defined", "goto", "break", "continue", "struct", "union", "enum", "typedef",
}

HLL_IGNORED_CALLS = {
    "HLL_LIBRARY", "HLL_EXPORT", "HLL_OVERLOAD", "HLL_TODO_EXPORT",
    "HLL_WARN_UNIMPLEMENTED", "HLL_QUIET_UNIMPLEMENTED",
    "static_library_replace",
}


def encode_sig(ret_kind: int, params: Sequence[str]) -> int:
    nargs = len(params)
    if nargs > MAX_WASM_HLL_ARGS:
        raise ValueError(f"HLL function has {nargs} args, exceeding max {MAX_WASM_HLL_ARGS}")
    fmask = 0
    for idx, p in enumerate(params):
        if p == "F":
            fmask |= 1 << idx
        elif p != "I":
            raise ValueError(f"Unsupported wasm32 param kind '{p}' at arg {idx}")
    return ((ret_kind & 0x3) << 30) | ((nargs & 0x1F) << 25) | (fmask & 0x1FFFFFF)


def decode_sig(sig: int) -> Tuple[int, Tuple[str, ...]]:
    ret_kind = (sig >> 30) & 0x3
    nargs = (sig >> 25) & 0x1F
    fmask = sig & 0x1FFFFFF
    params = tuple("F" if (fmask & (1 << i)) else "I" for i in range(nargs))
    return ret_kind, params


def format_sig(sig: int) -> str:
    ret_kind, params = decode_sig(sig)
    pstr = "".join(params) if params else "0"
    return f"{RET_NAMES[ret_kind]}_{pstr}"


def strip_comments(text: str) -> str:
    """Remove C block and line comments while keeping string literals intact."""
    out: List[str] = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            quote = c
            out.append(c)
            i += 1
            while i < n:
                ch = text[i]
                out.append(ch)
                i += 1
                if ch == "\\" and i < n:
                    out.append(text[i])
                    i += 1
                elif ch == quote:
                    break
        elif c == "/" and i + 1 < n and text[i + 1] == "/":
            i += 2
            while i < n and text[i] != "\n":
                i += 1
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def join_continued_lines(text: str) -> str:
    return re.sub(r"\\\r?\n", " ", text)


def split_top_level(s: str, sep: str = ",") -> List[str]:
    """Split s on sep at nesting depth 0 (outside (), [], {}, strings)."""
    parts: List[str] = []
    cur: List[str] = []
    depth = 0
    i = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c == '"' or c == "'":
            quote = c
            cur.append(c)
            i += 1
            while i < n:
                ch = s[i]
                cur.append(ch)
                i += 1
                if ch == "\\" and i < n:
                    cur.append(s[i])
                    i += 1
                elif ch == quote:
                    break
            continue
        if c in "([{":
            depth += 1
            cur.append(c)
        elif c in ")]}":
            depth = max(0, depth - 1)
            cur.append(c)
        elif c == sep and depth == 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    parts.append("".join(cur))
    return parts


def find_matching_delim(text: str, open_pos: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    i = open_pos
    n = len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            quote = c
            i += 1
            while i < n:
                ch = text[i]
                i += 1
                if ch == "\\" and i < n:
                    i += 1
                elif ch == quote:
                    break
            continue
        if c == open_ch:
            depth += 1
        elif c == close_ch:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def parse_local_macros(
    text: str,
) -> Tuple[Dict[str, Tuple[Optional[List[str]], str]], Dict[str, str], str]:
    """Extract file-local #define macros and identifier aliases."""
    macros: Dict[str, Tuple[Optional[List[str]], str]] = {}
    aliases: Dict[str, str] = {}
    cleaned_lines: List[str] = []
    for line in text.splitlines():
        m = re.match(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)(?:\(([^)]*)\))?[ \t]*(.*)$", line)
        if m:
            name = m.group(1)
            raw_params = m.group(2)
            body = m.group(3).strip()
            # Keep only useful macros that generate code/exports/replacements.
            if name not in HLL_IGNORED_CALLS and body:
                if raw_params is not None:
                    params = [p.strip() for p in raw_params.split(",") if p.strip()]
                    macros[name] = (params, body)
                else:
                    if re.fullmatch(r"[A-Za-z_]\w*", body) and body != name:
                        aliases[name] = body
                    # Only expand object-like macros containing HLL_EXPORT/HLL_OVERLOAD/HLL_TODO_EXPORT
                    if any(k in body for k in ("HLL_EXPORT", "HLL_OVERLOAD", "HLL_TODO_EXPORT")):
                        macros[name] = (None, body)
            cleaned_lines.append("")
            continue
        if re.match(r"^[ \t]*#[ \t]*(?:undef|include|ifdef|ifndef|if|elif|else|endif|pragma)\b", line):
            cleaned_lines.append("")
            continue
        cleaned_lines.append(line)
    return macros, aliases, "\n".join(cleaned_lines)


def apply_func_macro(params: List[str], body: str, args: List[str]) -> str:
    """Substitute macro parameters with # stringizing and ## token pasting."""
    varargs = False
    if params and params[-1] == "...":
        varargs = True
        fixed_params = params[:-1]
    else:
        fixed_params = params

    mapping: Dict[str, str] = {}
    for idx, pname in enumerate(fixed_params):
        mapping[pname] = args[idx].strip() if idx < len(args) else ""
    if varargs:
        mapping["__VA_ARGS__"] = ", ".join(a.strip() for a in args[len(fixed_params):])

    res = body
    # Handle #param stringizing first
    for pname, val in mapping.items():
        if pname == "__VA_ARGS__":
            continue
        res = re.sub(rf"(?<!#)#\s*\b{re.escape(pname)}\b", lambda _, v=val: f'"{v}"', res)
    # Handle ## token pasting around param identifiers
    for pname, val in mapping.items():
        res = re.sub(rf"\b{re.escape(pname)}\b", lambda _, v=val: v, res)
    res = re.sub(r"\s*##\s*", "", res)
    return res


def expand_macros(text: str, macros: Dict[str, Tuple[Optional[List[str]], str]]) -> str:
    """Expand selected file-local macros (export lists and function-generator macros)."""
    if not macros:
        return text

    # Restrict function-like expansion to macros whose body generates functions,
    # HLL exports/overloads, or static_library_replace calls.
    interesting_func_macros: Dict[str, Tuple[List[str], str]] = {}
    object_macros: Dict[str, str] = {}
    func_candidates: Dict[str, Tuple[List[str], str]] = {}
    for name, (params, body) in macros.items():
        if params is None:
            object_macros[name] = body
        else:
            func_candidates[name] = (params, body)
            has_decl_or_hll = (
                "HLL_" in body
                or "static_library_replace" in body
                or (
                    ("{" in body or ";" in body)
                    and any(
                        k in body
                        for k in ("static ", "void ", "int ", "bool ", "float ", "struct ", "type ")
                    )
                )
            )
            if has_decl_or_hll:
                interesting_func_macros[name] = (params, body)

    # Fixed-point closure: also include macros whose body invokes another interesting macro
    # (e.g. SCROLLBAR_NAMES -> SCROLLBAR_NAME_API, SLIDER_NAMES -> SLIDER_NAME_API).
    while True:
        added = False
        for name, (params, body) in func_candidates.items():
            if name in interesting_func_macros:
                continue
            if any(re.search(rf"\b{re.escape(target)}\s*\(", body) for target in interesting_func_macros):
                interesting_func_macros[name] = (params, body)
                added = True
        if not added:
            break

    cur = text
    for _ in range(5):
        changed = False
        # Expand object-like export list macros
        if object_macros:
            pat = re.compile(r"\b(" + "|".join(re.escape(k) for k in object_macros) + r")\b")
            nxt = pat.sub(lambda m: object_macros[m.group(1)], cur)
            if nxt != cur:
                cur = nxt
                changed = True

        # Expand function-like generator macros
        if interesting_func_macros:
            fpat = re.compile(r"\b(" + "|".join(re.escape(k) for k in interesting_func_macros) + r")\s*\(")
            out: List[str] = []
            pos = 0
            while True:
                m = fpat.search(cur, pos)
                if not m:
                    out.append(cur[pos:])
                    break
                name = m.group(1)
                open_paren = m.end() - 1
                close_paren = find_matching_delim(cur, open_paren, "(", ")")
                if close_paren < 0:
                    out.append(cur[pos:])
                    break
                raw_arg_str = cur[open_paren + 1 : close_paren]
                args = split_top_level(raw_arg_str) if raw_arg_str.strip() else []
                params, body = interesting_func_macros[name]
                expanded = apply_func_macro(params, body, args)
                out.append(cur[pos : m.start()])
                out.append(expanded)
                pos = close_paren + 1
                changed = True
            cur = "".join(out)

        if not changed:
            break
    return cur


def remove_attributes(s: str) -> str:
    while "__attribute__" in s:
        idx = s.find("__attribute__")
        p = s.find("(", idx)
        if p < 0:
            break
        end = find_matching_delim(s, p, "(", ")")
        if end < 0:
            break
        s = s[:idx] + " " + s[end + 1 :]
    return s


def classify_c_type(raw_type: str, is_return: bool, context: str) -> Tuple[int, str]:
    """Map a C parameter or return type string to wasm32 ABI type.

    Returns (ret_kind, param_kind) where ret_kind is WASM_RET_* and param_kind is 'I'/'F'.
    """
    t = remove_attributes(raw_type).strip()
    t = re.sub(r"\b(?:possibly_unused|static|inline|__inline__|extern|register|const|volatile|restrict|_Noreturn|noreturn)\b", " ", t)
    t = re.sub(r"\s+", " ", t).strip()

    # Any pointer, array, or function pointer -> i32 on wasm32
    if "*" in t or "[" in t or "(" in t:
        return WASM_RET_I32, "I"

    # Strip trailing parameter identifier if not a return type
    if not is_return:
        tokens = t.split()
        if len(tokens) >= 2:
            # Known multi-word C types where the last word is part of the type, not a variable name
            type_words = {
                "int", "char", "short", "long", "signed", "unsigned", "float",
                "double", "void", "bool", "_Bool", "struct", "union", "enum",
                "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
                "int64_t", "uint64_t", "size_t", "ssize_t", "intptr_t", "uintptr_t",
                "Sint32", "Uint32", "Sint16", "Uint16", "Uint8", "Sint8", "GLuint", "GLint", "GLenum",
            }
            # If the form is `struct Tag name` or `enum Tag name`, drop `name`.
            if tokens[0] in ("struct", "union", "enum"):
                if len(tokens) >= 3:
                    tokens = tokens[:2]
            elif tokens[-1] not in type_words:
                tokens = tokens[:-1]
            t = " ".join(tokens)

    if t == "void":
        if is_return:
            return WASM_RET_VOID, "I"
        raise ValueError(f"Unexpected bare 'void' parameter in {context}")

    if t == "float":
        return WASM_RET_F32, "F"

    if t == "double" or t == "long double":
        raise ValueError(f"Unsupported 'double' type in HLL function {context}: {raw_type!r}")

    if t in ("int64_t", "uint64_t", "long long", "long long int", "signed long long",
             "unsigned long long", "unsigned long long int", "intmax_t", "uintmax_t"):
        if is_return:
            return WASM_RET_I64, "I"
        raise ValueError(f"Unsupported 64-bit integer parameter in HLL function {context}: {raw_type!r}")

    # Detect bare struct/union passed or returned by value (ABI differs from i32!)
    if t.startswith("struct ") or t.startswith("union "):
        raise ValueError(f"Unsupported by-value aggregate in HLL function {context}: {raw_type!r}")

    # All remaining integer, bool, enum, and scalar typedef types lower to i32 in wasm32.
    return WASM_RET_I32, "I"


def parse_param_list(raw_params: str, context: str) -> Tuple[str, ...]:
    s = raw_params.strip()
    if not s or s == "void":
        return ()
    parts = split_top_level(s, ",")
    out: List[str] = []
    for part in parts:
        p = part.strip()
        if not p:
            continue
        if p == "...":
            raise ValueError(f"Variadic HLL function not supported: {context}")
        _, pkind = classify_c_type(p, is_return=False, context=context)
        out.append(pkind)
    return tuple(out)


def extract_c_function_sigs(
    text: str,
    filepath: str,
    is_header: bool,
) -> Tuple[Dict[str, Tuple[int, Tuple[str, ...]]], Dict[str, Tuple[int, Tuple[str, ...]]]]:
    """Extract (local_sigs, global_sigs) from preprocessed C file text."""
    local_sigs: Dict[str, Tuple[int, Tuple[str, ...]]] = {}
    global_sigs: Dict[str, Tuple[int, Tuple[str, ...]]] = {}

    # 1. Parse HLL_WARN_UNIMPLEMENTED / HLL_QUIET_UNIMPLEMENTED definitions directly.
    for macro_name in ("HLL_WARN_UNIMPLEMENTED", "HLL_QUIET_UNIMPLEMENTED"):
        pat = re.compile(rf"\b{macro_name}\s*\(")
        pos = 0
        while True:
            m = pat.search(text, pos)
            if not m:
                break
            open_p = m.end() - 1
            close_p = find_matching_delim(text, open_p, "(", ")")
            if close_p < 0:
                break
            pos = close_p + 1
            raw = text[open_p + 1 : close_p]
            parts = split_top_level(raw, ",")
            if len(parts) < 4:
                continue
            rtype = parts[1].strip()
            libname = parts[2].strip()
            fname = parts[3].strip()
            c_name = f"{libname}_{fname}"
            params_str = ", ".join(p.strip() for p in parts[4:]) if len(parts) > 4 else "void"
            ctx = f"{filepath}:{c_name}"
            ret_kind, _ = classify_c_type(rtype, is_return=True, context=ctx)
            params = parse_param_list(params_str, ctx)
            local_sigs[c_name] = (ret_kind, params)

    # 2. Scan top-level (brace depth 0) function definitions and prototypes.
    # Replace brace-delimited bodies with ';' while tracking depth so we only
    # inspect top-level declarations/definitions.
    top_chunks: List[str] = []
    i = 0
    n = len(text)
    depth = 0
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            quote = c
            if depth == 0:
                top_chunks.append(c)
            i += 1
            while i < n:
                ch = text[i]
                if depth == 0:
                    top_chunks.append(ch)
                i += 1
                if ch == "\\" and i < n:
                    if depth == 0:
                        top_chunks.append(text[i])
                    i += 1
                elif ch == quote:
                    break
            continue
        if c == "{":
            if depth == 0:
                top_chunks.append(" { } ")
            depth += 1
        elif c == "}":
            depth = max(0, depth - 1)
        elif depth == 0:
            top_chunks.append(c)
        i += 1

    top_text = "".join(top_chunks)
    top_text = remove_attributes(top_text)

    # Match top-level statements separated by ';' or '{ }'
    decl_pat = re.compile(
        r"(?:^|[;{}])\s*"
        r"(?P<ret>(?:(?:static|inline|__inline__|extern|const|volatile|unsigned|signed|"
        r"long|short|struct|union|enum|_Noreturn|noreturn|possibly_unused)\s+)*"
        r"[A-Za-z_]\w*(?:\s*\*+)*\s*\*?\s*)"
        r"(?P<name>[A-Za-z_]\w*)\s*\(",
        re.M,
    )

    pos = 0
    while True:
        m = decl_pat.search(top_text, pos)
        if not m:
            break
        name = m.group("name")
        ret_raw = m.group("ret").strip()
        open_p = m.end() - 1
        close_p = find_matching_delim(top_text, open_p, "(", ")")
        if close_p < 0:
            pos = m.end()
            continue
        pos = close_p + 1

        if name in C_KEYWORDS or name in HLL_IGNORED_CALLS:
            continue
        if ret_raw.startswith("typedef ") or " typedef " in f" {ret_raw} ":
            continue
        if "=" in ret_raw:
            continue

        # Must be immediately followed by '{' or ';' (optional whitespace/attributes)
        after = top_text[close_p + 1 : close_p + 40].lstrip()
        if not (after.startswith("{") or after.startswith(";")):
            continue

        raw_params = top_text[open_p + 1 : close_p]
        is_static = bool(re.search(r"\bstatic\b", ret_raw))
        ctx = f"{filepath}:{name}"
        try:
            ret_kind, _ = classify_c_type(ret_raw, is_return=True, context=ctx)
            params = parse_param_list(raw_params, ctx)
        except ValueError:
            # Non-HLL helper functions (e.g., taking structs/doubles/varargs) can be skipped here;
            # if an HLL export actually references one, resolution will explicitly fail below.
            continue

        # Prefer definitions ('{') over forward declarations (';')
        is_def = after.startswith("{")
        if is_def or name not in local_sigs:
            local_sigs[name] = (ret_kind, params)
        if not is_static:
            if is_def or (is_header and name not in global_sigs) or name not in global_sigs:
                global_sigs[name] = (ret_kind, params)

    return local_sigs, global_sigs


def extract_c_func_identifiers(expr: str) -> List[str]:
    """Extract C function pointer identifier(s) from an HLL_EXPORT or replace expression."""
    s = expr.strip()
    if s in ("NULL", "0", "(void*)0", "(void *)0"):
        return []
    # Strip ternary expressions like: cond ? (void *)fn1 : (void *)fn2
    if "?" in s and ":" in s:
        q_idx = s.find("?")
        rest = s[q_idx + 1 :]
        parts = split_top_level(rest, ":")
        out: List[str] = []
        for p in parts:
            out.extend(extract_c_func_identifiers(p))
        return out
    # Strip leading casts like (void *) or (void*) and leading &
    while True:
        s = s.strip()
        m = re.match(r"^\(\s*[^()]*\*\s*\)\s*(.*)$", s)
        if m:
            s = m.group(1)
            continue
        if s.startswith("&"):
            s = s[1:]
            continue
        break
    if re.fullmatch(r"[A-Za-z_]\w*", s):
        if s == "NULL":
            return []
        return [s]
    return []


def extract_resolver_targets(text: str, resolver_name: str) -> List[str]:
    """Find all C function identifiers returned by an HLL_OVERLOAD resolver function."""
    m = re.search(rf"\b{re.escape(resolver_name)}\s*\([^)]*\)\s*\{{", text)
    if not m:
        return []
    brace_pos = m.end() - 1
    end_pos = find_matching_delim(text, brace_pos, "{", "}")
    if end_pos < 0:
        return []
    body = text[brace_pos + 1 : end_pos]
    targets: List[str] = []
    for rm in re.finditer(r"\breturn\s+([^;]+);", body):
        targets.extend(extract_c_func_identifiers(rm.group(1)))
    return targets


def parse_all_hll(src_dir: Path):
    """Parse xsystem4 sources and return (c_sigs_table, all_distinct_sigs, stats)."""
    # Step 1: Collect global C function signatures from all headers and non-hll sources.
    global_sigs: Dict[str, Tuple[int, Tuple[str, ...]]] = dict(STDLIB_SIGS)
    global_aliases: Dict[str, str] = {}
    file_local_sigs: Dict[str, Dict[str, Tuple[int, Tuple[str, ...]]]] = {}
    file_local_aliases: Dict[str, Dict[str, str]] = {}
    hll_expanded_texts: Dict[str, str] = {}

    header_files = sorted(
        glob.glob(str(src_dir / "include" / "**" / "*.h"), recursive=True)
        + glob.glob(str(src_dir / "src" / "**" / "*.h"), recursive=True)
        + glob.glob(str(src_dir / "subprojects" / "libsys4" / "include" / "**" / "*.h"), recursive=True)
    )
    non_hll_c_files = sorted(
        f for f in glob.glob(str(src_dir / "src" / "**" / "*.c"), recursive=True)
        if f"{os.sep}hll{os.sep}" not in f
    )
    hll_c_files = sorted(glob.glob(str(src_dir / "src" / "hll" / "*.c")))

    for path in header_files + non_hll_c_files:
        raw = Path(path).read_text(encoding="utf-8", errors="replace")
        txt = join_continued_lines(strip_comments(raw))
        macros, aliases, cleaned = parse_local_macros(txt)
        if path.endswith(".h"):
            global_aliases.update(aliases)
        expanded = expand_macros(cleaned, macros)
        _, g_sigs = extract_c_function_sigs(expanded, path, is_header=path.endswith(".h"))
        for k, v in g_sigs.items():
            # Definitions in .c files take priority over header declarations, both are valid.
            if not path.endswith(".h") or k not in global_sigs:
                global_sigs[k] = v

    for path in hll_c_files:
        raw = Path(path).read_text(encoding="utf-8", errors="replace")
        txt = join_continued_lines(strip_comments(raw))
        macros, aliases, cleaned = parse_local_macros(txt)
        file_local_aliases[path] = aliases
        expanded = expand_macros(cleaned, macros)
        hll_expanded_texts[path] = expanded
        l_sigs, g_sigs = extract_c_function_sigs(expanded, path, is_header=False)
        file_local_sigs[path] = l_sigs
        for k, v in g_sigs.items():
            if k not in global_sigs:
                global_sigs[k] = v

    def resolve_fn(path: str, c_name: str) -> Tuple[int, Tuple[str, ...]]:
        cur = c_name
        seen: Set[str] = set()
        while cur not in seen:
            seen.add(cur)
            if cur in file_local_sigs.get(path, {}):
                return file_local_sigs[path][cur]
            if cur in global_sigs:
                return global_sigs[cur]
            if cur in file_local_aliases.get(path, {}):
                cur = file_local_aliases[path][cur]
                continue
            if cur in global_aliases:
                cur = global_aliases[cur]
                continue
            break
        raise RuntimeError(f"Unable to resolve C function signature for '{c_name}' referenced in {path}")

    # Step 2: Parse all HLL_LIBRARY blocks, manual struct static_library blocks,
    # HLL_OVERLOAD resolvers, and static_library_replace calls.
    #
    # Track per (lib_key, func_name):
    #   - sigs: set of uint32_t encoded wasm32 signatures
    #   - overloaded: bool
    #   - replaced: bool
    entry_sigs: Dict[Tuple[str, str], Set[int]] = defaultdict(set)
    overloaded_entries: Set[Tuple[str, str]] = set()
    all_distinct_sigs: Set[int] = set()
    total_exports = 0
    total_overloads = 0
    total_replacements = 0
    libraries_seen: Set[str] = set()

    for path in hll_c_files:
        text = hll_expanded_texts[path]

        # 2a. HLL_LIBRARY(LibName, ...)
        lib_pat = re.compile(r"\bHLL_LIBRARY\s*\(\s*([A-Za-z_]\w*)\s*,")
        pos = 0
        while True:
            m = lib_pat.search(text, pos)
            if not m:
                break
            lib_key = m.group(1)
            open_p = text.find("(", m.start())
            close_p = find_matching_delim(text, open_p, "(", ")")
            if close_p < 0:
                raise RuntimeError(f"Unclosed HLL_LIBRARY({lib_key}, ...) in {path}")
            pos = close_p + 1
            libraries_seen.add(lib_key)
            body = text[m.end() : close_p]

            for em in re.finditer(r"\bHLL_EXPORT\s*\(\s*([A-Za-z_]\w*)\s*,\s*([^)]+)\)", body):
                fname = em.group(1)
                expr = em.group(2).strip()
                c_names = extract_c_func_identifiers(expr)
                if not c_names:
                    continue
                for cname in c_names:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)
                    total_exports += 1

            for om in re.finditer(r"\bHLL_OVERLOAD\s*\(\s*([A-Za-z_]\w*)\s*,\s*([A-Za-z_]\w*)\s*\)", body):
                fname = om.group(1)
                resolver = om.group(2)
                overloaded_entries.add((lib_key, fname))
                total_overloads += 1
                targets = extract_resolver_targets(text, resolver)
                if not targets:
                    raise RuntimeError(
                        f"Could not extract any target functions from HLL_OVERLOAD resolver "
                        f"'{resolver}' for {lib_key}.{fname} in {path}"
                    )
                for cname in targets:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)

        # 2b. Manual `struct static_library lib_<LibKey> = { ... };` (e.g. KiwiSoundEngine_v12)
        manual_pat = re.compile(r"\bstruct\s+static_library\s+lib_([A-Za-z_]\w*)\s*=\s*\{")
        pos = 0
        while True:
            m = manual_pat.search(text, pos)
            if not m:
                break
            lib_key = m.group(1)
            open_b = m.end() - 1
            close_b = find_matching_delim(text, open_b, "{", "}")
            if close_b < 0:
                raise RuntimeError(f"Unclosed struct static_library lib_{lib_key} in {path}")
            pos = close_b + 1
            libraries_seen.add(lib_key)
            body = text[open_b + 1 : close_b]

            for em in re.finditer(r"\bHLL_EXPORT\s*\(\s*([A-Za-z_]\w*)\s*,\s*([^)]+)\)", body):
                fname = em.group(1)
                c_names = extract_c_func_identifiers(em.group(2).strip())
                for cname in c_names:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)
                    total_exports += 1

            for om in re.finditer(r"\bHLL_OVERLOAD\s*\(\s*([A-Za-z_]\w*)\s*,\s*([A-Za-z_]\w*)\s*\)", body):
                fname = om.group(1)
                resolver = om.group(2)
                overloaded_entries.add((lib_key, fname))
                total_overloads += 1
                targets = extract_resolver_targets(text, resolver)
                if not targets:
                    raise RuntimeError(
                        f"Could not extract any target functions from resolver '{resolver}' "
                        f"for {lib_key}.{fname} in {path}"
                    )
                for cname in targets:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)

        # 2c. Direct static_library_replace(&lib_<LibKey>, "FuncName", expr)
        rep_pat = re.compile(r"\bstatic_library_replace\s*\(")
        pos = 0
        while True:
            m = rep_pat.search(text, pos)
            if not m:
                break
            open_p = m.end() - 1
            close_p = find_matching_delim(text, open_p, "(", ")")
            if close_p < 0:
                break
            pos = close_p + 1
            parts = split_top_level(text[open_p + 1 : close_p], ",")
            if len(parts) != 3:
                continue
            lib_arg, name_arg, fn_arg = [p.strip() for p in parts]
            lm = re.fullmatch(r"&\s*lib_([A-Za-z_]\w*)", lib_arg)
            nm = re.fullmatch(r'"([^"]+)"', name_arg)
            if lm and nm:
                lib_key = lm.group(1)
                fname = nm.group(1)
                c_names = extract_c_func_identifiers(fn_arg)
                if not c_names:
                    raise RuntimeError(
                        f"Could not extract target from static_library_replace({lib_arg}, {name_arg}, {fn_arg}) in {path}"
                    )
                for cname in c_names:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)
                    total_replacements += 1

        # 2d. Table-driven static_library_replace (e.g. MainEXFile.c & MainEXFile_v12.c:
        # `const struct static_hll_function functions[] = { HLL_EXPORT(...), ... };`)
        tbl_pat = re.compile(r"\bstruct\s+static_hll_function\s+\w+\s*\[\s*\]\s*=\s*\{")
        pos = 0
        while True:
            m = tbl_pat.search(text, pos)
            if not m:
                break
            open_b = m.end() - 1
            close_b = find_matching_delim(text, open_b, "{", "}")
            if close_b < 0:
                break
            pos = close_b + 1
            body = text[open_b + 1 : close_b]
            # Infer target library from following static_library_replace call or filename
            after = text[close_b + 1 : close_b + 250]
            lm = re.search(r"static_library_replace\s*\(\s*&\s*lib_([A-Za-z_]\w*)", after)
            if lm:
                lib_key = lm.group(1)
            elif Path(path).name == "MainEXFile_v12.c":
                lib_key = "MainEXFile"
            else:
                raise RuntimeError(f"Could not infer target library for static_hll_function[] table in {path}")
            for em in re.finditer(r"\bHLL_EXPORT\s*\(\s*([A-Za-z_]\w*)\s*,\s*([^)]+)\)", body):
                fname = em.group(1)
                c_names = extract_c_func_identifiers(em.group(2).strip())
                for cname in c_names:
                    sig = encode_sig(*resolve_fn(path, cname))
                    entry_sigs[(lib_key, fname)].add(sig)
                    all_distinct_sigs.add(sig)
                    total_replacements += 1

    # Step 3: Build sorted lookup tables:
    #   - c_sigs_table: fixed (non-overloaded, single-signature) entries "LibKey.FuncName" -> sig
    #   - multi_sigs_table: overloaded or multi-signature replaced entries ("LibKey.FuncName", sig)
    # Skip internal lifecycle hooks (_PreLink, _ModuleInit, _ModuleFini) since those are called directly.
    c_sigs_table: List[Tuple[str, int]] = []
    multi_sig_entries: Dict[str, Set[int]] = {}
    for (lib_key, fname), sigs in entry_sigs.items():
        if fname in ("_PreLink", "_ModuleInit", "_ModuleFini"):
            continue
        full_key = f"{lib_key}.{fname}"
        if (lib_key, fname) in overloaded_entries or len(sigs) != 1:
            multi_sig_entries[full_key] = sigs
            continue
        c_sigs_table.append((full_key, next(iter(sigs))))

    c_sigs_table.sort(key=lambda item: item[0].encode("ascii"))
    multi_sigs_table: List[Tuple[str, int]] = []
    for full_key in sorted(multi_sig_entries.keys(), key=lambda s: s.encode("ascii")):
        for sig in sorted(multi_sig_entries[full_key]):
            multi_sigs_table.append((full_key, sig))

    # Add common 0-8 arg fallback signatures to the dispatch switch so overloads or
    # unexpected AIN declarations never fail to find a trampoline.
    fallback_sigs: Set[int] = set()
    for ret_kind in (WASM_RET_VOID, WASM_RET_I32, WASM_RET_F32):
        for nargs in range(0, 9):
            fallback_sigs.add(encode_sig(ret_kind, ("I",) * nargs))
        # Common 1-4 arg float signatures (all combinations of I/F)
        for nargs in range(1, 5):
            for fmask in range(1, 1 << nargs):
                params = tuple("F" if (fmask & (1 << i)) else "I" for i in range(nargs))
                fallback_sigs.add(encode_sig(ret_kind, params))
    # Also support i64 return with 0-4 integer args just in case
    for nargs in range(0, 5):
        fallback_sigs.add(encode_sig(WASM_RET_I64, ("I",) * nargs))

    all_dispatch_sigs = sorted(all_distinct_sigs | fallback_sigs)

    stats = {
        "libraries": len(libraries_seen),
        "total_exports": total_exports,
        "total_overloads": total_overloads,
        "total_replacements": total_replacements,
        "fixed_table_entries": len(c_sigs_table),
        "multi_sig_excluded": len(multi_sig_entries),
        "multi_sig_variants": len(multi_sigs_table),
        "distinct_hll_sigs": len(all_distinct_sigs),
        "total_dispatch_sigs": len(all_dispatch_sigs),
        "multi_sig_entries": multi_sig_entries,
        "multi_sigs_table": multi_sigs_table,
        "all_hll_sigs": sorted(all_distinct_sigs),
    }
    return c_sigs_table, all_dispatch_sigs, stats


def render_c_include(
    c_sigs_table: Sequence[Tuple[str, int]],
    dispatch_sigs: Sequence[int],
    stats: Dict[str, object],
) -> str:
    multi_sigs_table: Sequence[Tuple[str, int]] = stats.get("multi_sigs_table", ())  # type: ignore[assignment]
    lines: List[str] = []
    lines.append("/* Auto-generated by xsystem4/tools/gen_wasm_hll_sigs.py — DO NOT EDIT. */")
    lines.append(
        f"/* Libraries: {stats['libraries']}, fixed C sig entries: {stats['fixed_table_entries']}, "
        f"multi-sig variants: {len(multi_sigs_table)}, "
        f"distinct HLL sigs: {stats['distinct_hll_sigs']}, total dispatch cases: {stats['total_dispatch_sigs']} */"
    )
    lines.append("")
    lines.append("#ifndef WASM_HLL_DISPATCH_INC")
    lines.append("#define WASM_HLL_DISPATCH_INC")
    lines.append("")
    lines.append("#include <stdbool.h>")
    lines.append("#include <stdint.h>")
    lines.append("#include <stdio.h>")
    lines.append("#include <string.h>")
    lines.append("")
    lines.append("#define WASM_RET_VOID 0u")
    lines.append("#define WASM_RET_I32  1u")
    lines.append("#define WASM_RET_F32  2u")
    lines.append("#define WASM_RET_I64  3u")
    lines.append("")
    lines.append("#define WASM_HLL_SIG(ret, nargs, fmask) \\")
    lines.append("	((((uint32_t)(ret) & 0x3u) << 30) | (((uint32_t)(nargs) & 0x1Fu) << 25) | ((uint32_t)(fmask) & 0x1FFFFFFu))")
    lines.append("#define WASM_HLL_SIG_RET(sig)   (((uint32_t)(sig) >> 30) & 0x3u)")
    lines.append("#define WASM_HLL_SIG_NARGS(sig) (((uint32_t)(sig) >> 25) & 0x1Fu)")
    lines.append("#define WASM_HLL_SIG_FMASK(sig) ((uint32_t)(sig) & 0x1FFFFFFu)")
    lines.append("")
    lines.append("struct wasm_hll_c_sig_entry {")
    lines.append("\tconst char *key;")
    lines.append("\tuint32_t sig;")
    lines.append("};")
    lines.append("")
    lines.append("static const struct wasm_hll_c_sig_entry wasm_hll_c_sigs[] = {")
    for key, sig in c_sigs_table:
        lines.append(f'\t{{ "{key}", 0x{sig:08x}u }}, /* {format_sig(sig)} */')
    lines.append("};")
    lines.append("")
    lines.append("static const struct wasm_hll_c_sig_entry wasm_hll_multi_sigs[] = {")
    for key, sig in multi_sigs_table:
        lines.append(f'\t{{ "{key}", 0x{sig:08x}u }}, /* {format_sig(sig)} */')
    lines.append("};")
    lines.append("")
    lines.append("static bool wasm_hll_lookup_c_sig(const char *lib_name, const char *func_name, uint32_t *out_sig)")
    lines.append("{")
    lines.append("\tchar key[256];")
    lines.append('\tint n = snprintf(key, sizeof(key), "%s.%s", lib_name, func_name);')
    lines.append("\tif (n <= 0 || (size_t)n >= sizeof(key))")
    lines.append("\t\treturn false;")
    lines.append("\tsize_t lo = 0;")
    lines.append("\tsize_t hi = sizeof(wasm_hll_c_sigs) / sizeof(wasm_hll_c_sigs[0]);")
    lines.append("\twhile (lo < hi) {")
    lines.append("\t\tsize_t mid = lo + (hi - lo) / 2;")
    lines.append("\t\tint cmp = strcmp(key, wasm_hll_c_sigs[mid].key);")
    lines.append("\t\tif (cmp == 0) {")
    lines.append("\t\t\t*out_sig = wasm_hll_c_sigs[mid].sig;")
    lines.append("\t\t\treturn true;")
    lines.append("\t\t}")
    lines.append("\t\tif (cmp < 0)")
    lines.append("\t\t\thi = mid;")
    lines.append("\t\telse")
    lines.append("\t\t\tlo = mid + 1;")
    lines.append("\t}")
    lines.append("\treturn false;")
    lines.append("}")
    lines.append("")
    lines.append("static uint32_t wasm_hll_resolve_c_sig(const char *lib_name, const char *func_name, uint32_t ain_sig, bool is_overload)")
    lines.append("{")
    lines.append("\tuint32_t c_sig = ain_sig;")
    lines.append("\tif (!is_overload && wasm_hll_lookup_c_sig(lib_name, func_name, &c_sig))")
    lines.append("\t\treturn c_sig;")
    lines.append("\tchar key[256];")
    lines.append('\tint n = snprintf(key, sizeof(key), "%s.%s", lib_name, func_name);')
    lines.append("\tif (n <= 0 || (size_t)n >= sizeof(key))")
    lines.append("\t\treturn ain_sig;")
    lines.append("\tsize_t count = sizeof(wasm_hll_multi_sigs) / sizeof(wasm_hll_multi_sigs[0]);")
    lines.append("\tsize_t lo = 0, hi = count;")
    lines.append("\twhile (lo < hi) {")
    lines.append("\t\tsize_t mid = lo + (hi - lo) / 2;")
    lines.append("\t\tif (strcmp(wasm_hll_multi_sigs[mid].key, key) < 0)")
    lines.append("\t\t\tlo = mid + 1;")
    lines.append("\t\telse")
    lines.append("\t\t\thi = mid;")
    lines.append("\t}")
    lines.append("\tuint32_t ain_args = ain_sig & 0x3FFFFFFFu;")
    lines.append("\tuint32_t args_match = 0;")
    lines.append("\tint args_match_count = 0;")
    lines.append("\tfor (size_t i = lo; i < count && strcmp(wasm_hll_multi_sigs[i].key, key) == 0; i++) {")
    lines.append("\t\tuint32_t cand = wasm_hll_multi_sigs[i].sig;")
    lines.append("\t\tif (cand == ain_sig)")
    lines.append("\t\t\treturn ain_sig;")
    lines.append("\t\tif ((cand & 0x3FFFFFFFu) == ain_args) {")
    lines.append("\t\t\targs_match = cand;")
    lines.append("\t\t\targs_match_count++;")
    lines.append("\t\t}")
    lines.append("\t}")
    lines.append("\tif (args_match_count == 1)")
    lines.append("\t\treturn args_match;")
    lines.append("\treturn ain_sig;")
    lines.append("}")
    lines.append("")
    lines.append("static inline float wasm_hll_u32_to_f32(uint32_t u)")
    lines.append("{")
    lines.append("\tfloat f;")
    lines.append("\tmemcpy(&f, &u, sizeof(f));")
    lines.append("\treturn f;")
    lines.append("}")
    lines.append("")
    lines.append("static bool wasm_hll_invoke(void *fn, uint32_t c_sig, uint32_t ain_ret_kind, const uint32_t *wargs, void *r_buf)")
    lines.append("{")
    lines.append("\tswitch (c_sig) {")
    for sig in dispatch_sigs:
        ret_kind, params = decode_sig(sig)
        c_ret = {
            WASM_RET_VOID: "void",
            WASM_RET_I32: "int32_t",
            WASM_RET_F32: "float",
            WASM_RET_I64: "int64_t",
        }[ret_kind]
        if params:
            c_params = ", ".join("float" if p == "F" else "uint32_t" for p in params)
            c_args = ", ".join(
                f"wasm_hll_u32_to_f32(wargs[{i}])" if p == "F" else f"wargs[{i}]"
                for i, p in enumerate(params)
            )
        else:
            c_params = "void"
            c_args = ""
        fn_cast = f"(({c_ret} (*)({c_params}))fn)({c_args})"
        lines.append(f"\tcase 0x{sig:08x}u: {{ /* {format_sig(sig)} */")
        if ret_kind == WASM_RET_VOID:
            lines.append(f"\t\t{fn_cast};")
        elif ret_kind == WASM_RET_I32:
            lines.append(f"\t\tint32_t r = {fn_cast};")
            lines.append("\t\tif (ain_ret_kind != WASM_RET_VOID) memcpy(r_buf, &r, sizeof(r));")
        elif ret_kind == WASM_RET_F32:
            lines.append(f"\t\tfloat r = {fn_cast};")
            lines.append("\t\tif (ain_ret_kind != WASM_RET_VOID) memcpy(r_buf, &r, sizeof(r));")
        elif ret_kind == WASM_RET_I64:
            lines.append(f"\t\tint64_t r = {fn_cast};")
            lines.append("\t\tif (ain_ret_kind != WASM_RET_VOID) memcpy(r_buf, &r, sizeof(r));")
        lines.append("\t\treturn true;")
        lines.append("\t}")
    lines.append("\tdefault:")
    lines.append("\t\treturn false;")
    lines.append("\t}")
    lines.append("}")
    lines.append("")
    lines.append("#endif /* WASM_HLL_DISPATCH_INC */")
    lines.append("")
    return "\n".join(lines)


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Generate WASM32 HLL signature table and dispatcher.")
    parser.add_argument(
        "--src-dir",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Path to xsystem4 source directory (default: parent of tools/)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        required=True,
        help="Output path for generated wasm_hll_dispatch.inc",
    )
    parser.add_argument(
        "--verbose",
        action="store_true",
        help="Print summary statistics",
    )
    args = parser.parse_args(argv)

    c_sigs_table, dispatch_sigs, stats = parse_all_hll(args.src_dir)
    output = render_c_include(c_sigs_table, dispatch_sigs, stats)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    # Only rewrite if content changed so incremental CMake builds don't recompile ffi.c needlessly.
    if args.out.exists() and args.out.read_text(encoding="utf-8") == output:
        if args.verbose:
            print(f"[gen_wasm_hll_sigs] Up to date: {args.out}")
        return 0

    args.out.write_text(output, encoding="utf-8")
    if args.verbose:
        print(
            f"[gen_wasm_hll_sigs] Generated {args.out}: "
            f"{stats['libraries']} libs, {stats['total_exports']} exports, "
            f"{stats['total_overloads']} overloads, {stats['total_replacements']} replacements, "
            f"{stats['fixed_table_entries']} fixed sigs, {stats['distinct_hll_sigs']} distinct HLL sigs, "
            f"{stats['total_dispatch_sigs']} total dispatch cases"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
