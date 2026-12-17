#!/usr/bin/env python3
"""Single-process pre-warmed ROSIDL generator runner for drdds.

Reads a manifest of intercepted ROSIDL custom commands, pre-parses each unique
package .idl AST once in memory (with copy.deepcopy per caller and lazy caching
for dependency .idls), runs Wave 1 (rosidl_generator_type_description, if present)
sequentially in an isolated forked child, fans out Wave 2 across CPU cores via
os.fork() workers, emits introspection_cpp_fwd.hpp for Unity Build safety, and
synchronizes monotonic nanosecond timestamps on --stamp.
"""

from __future__ import annotations

import argparse
import copy
import json
import keyword
import os
import pathlib
import pickle
import re
import runpy
import selectors
import sys
import time
import traceback
import warnings


def _parse_cpu_list(text: str) -> list[int]:
    cpus: list[int] = []
    for part in text.strip().split(","):
        part = part.strip()
        if not part:
            continue
        if "-" in part:
            lo_s, hi_s = part.split("-", 1)
            if lo_s.isdigit() and hi_s.isdigit():
                lo, hi = int(lo_s), int(hi_s)
                if lo <= hi:
                    cpus.extend(range(lo, hi + 1))
        elif part.isdigit():
            cpus.append(int(part))
    return sorted(set(cpus))


_BIG_ARM_PARTS = {
    0xD08, 0xD09, 0xD0A, 0xD0B, 0xD0C, 0xD0D, 0xD0E,
    0xD40, 0xD41, 0xD44, 0xD47, 0xD48, 0xD49, 0xD4A, 0xD4B,
    0xD4C, 0xD4D, 0xD4E, 0xD4F, 0xD80, 0xD81, 0xD82, 0xD84,
    0xD85, 0xD87,
}
_LITTLE_ARM_PARTS = {0xD03, 0xD04, 0xD05, 0xD07, 0xD46}


def _detect_cpu_topology() -> tuple[list[int], bool]:
    """Return (pin_cpus, use_per_core_slots) strictly within current sched_getaffinity."""
    try:
        allowed = sorted(os.sched_getaffinity(0))
    except AttributeError:
        return [], False
    if len(allowed) <= 1:
        return [], False

    iso_env = os.environ.get("S10_TEST_ISOLATED_CORES")
    isolated: set[int] = set()
    if iso_env is not None:
        isolated = set(_parse_cpu_list(iso_env))
    else:
        iso_path = pathlib.Path("/sys/devices/system/cpu/isolated")
        try:
            if iso_path.is_file():
                isolated = set(_parse_cpu_list(iso_path.read_text(encoding="utf-8")))
        except OSError:
            pass

    big: list[int] = []
    big_env = os.environ.get("S10_TEST_BIG_CORES", "").strip()
    if big_env:
        req = set(_parse_cpu_list(big_env))
        big = [c for c in allowed if c in req]
    else:
        midr_big: list[int] = []
        midr_lit: list[int] = []
        midr_ok = True
        for cpu in allowed:
            mp = pathlib.Path(f"/sys/devices/system/cpu/cpu{cpu}/regs/identification/midr_el1")
            try:
                val = int(mp.read_text(encoding="utf-8").strip(), 16)
            except (OSError, ValueError):
                midr_ok = False
                break
            part = (val >> 4) & 0xFFF
            if part in _BIG_ARM_PARTS:
                midr_big.append(cpu)
            elif part in _LITTLE_ARM_PARTS:
                midr_lit.append(cpu)
            else:
                midr_ok = False
                break
        if midr_ok and midr_big and midr_lit:
            big = midr_big
        else:
            caps: dict[int, int] = {}
            for cpu in allowed:
                cp = pathlib.Path(f"/sys/devices/system/cpu/cpu{cpu}/cpu_capacity")
                try:
                    v = int(cp.read_text(encoding="utf-8").strip())
                    if v > 0:
                        caps[cpu] = v
                except (OSError, ValueError):
                    break
            if len(caps) == len(allowed):
                c_min, c_max = min(caps.values()), max(caps.values())
                if c_max * 2 >= c_min * 3:
                    thresh = (c_min + c_max) // 2
                    cap_big = [c for c in allowed if caps[c] > thresh]
                    cap_lit = [c for c in allowed if caps[c] <= thresh]
                    if cap_big and cap_lit:
                        big = cap_big

    if 0 < len(big) < len(allowed):
        is_iso = any(c in isolated for c in big)
        ordered = (big[1:] + big[:1]) if (is_iso and len(big) > 1) else big
        return ordered, is_iso

    if sum(1 for c in allowed if c in isolated) >= 2:
        return (allowed[1:] + allowed[:1]), True

    return [], False


def _set_affinity_safe(cpus: set[int] | list[int] | None) -> None:
    if not cpus:
        return
    try:
        os.sched_setaffinity(0, set(cpus))
    except (AttributeError, OSError):
        pass


def _load_manifest(path: str) -> list[dict]:
    jobs = []
    with open(path, "r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\n")
            if not line:
                continue
            parts = line.split("\t", 1)
            if len(parts) != 2:
                continue
            cwd, cmd_blob = parts
            tokens = [t for t in cmd_blob.split("<|>") if t != ""]
            if len(tokens) < 2:
                continue
            idx = 1
            if idx < len(tokens) and tokens[idx] == "ARGS":
                idx += 1
            if idx >= len(tokens):
                continue
            script = tokens[idx]
            cli_args = tokens[idx + 1:]
            args_file = None
            if "--generator-arguments-file" in cli_args:
                gi = cli_args.index("--generator-arguments-file")
                if gi + 1 < len(cli_args):
                    args_file = cli_args[gi + 1]
            wave = 1 if os.path.basename(script) == "rosidl_generator_type_description" else 2
            jobs.append({
                "name": os.path.basename(script),
                "script": script,
                "cli_args": cli_args,
                "args_file": args_file,
                "cwd": cwd,
                "wave": wave,
                "needs_wave1": False,
            })
    return jobs


def _collect_idl_paths(jobs: list[dict]) -> tuple[list[tuple[str, str]], set[str]]:
    """Return unique (base_path, rel_path) package idl_tuples, input paths, and mark Wave 1 deps."""
    seen_real: dict[str, tuple[str, str]] = {}
    input_files: set[str] = set()
    seen_paths: set[str] = set()
    for job in jobs:
        af = job.get("args_file")
        if not af or not os.path.exists(af):
            if job["wave"] == 2 and "--type-description-tuples" in job["cli_args"]:
                job["needs_wave1"] = True
            continue
        input_files.add(af)
        with open(af, "r", encoding="utf-8") as fh:
            data = json.load(fh)
        if job["name"] in ("rosidl_generator_c", "rosidl_typesupport_introspection_cpp"):
            job["output_dir"] = data["output_dir"]
            job["idl_tuples"] = data["idl_tuples"]
        if job["wave"] == 2:
            job["needs_wave1"] = bool(data.get("type_description_tuples")) or (
                "--type-description-tuples" in job["cli_args"]
            )
        for item in data.get("idl_tuples", []):
            if ":" in item:
                base, rel = item.rsplit(":", 1)
                abs_p = os.path.join(base, rel)
                if abs_p in seen_paths:
                    continue
                seen_paths.add(abs_p)
                real_p = os.path.realpath(abs_p)
                seen_real.setdefault(real_p, (base, rel))
                input_files.add(abs_p)
        for dep in data.get("target_dependencies", []):
            input_files.add(dep)
    return list(seen_real.values()), input_files


class _FastTextToken:
    __slots__ = ("text",)

    def __init__(self, text: str) -> None:
        self.text = text

    def run(self, interpreter, locals) -> None:
        interpreter.streams.top().write(self.text)


def _optimize_tokens(tokens, em_mod) -> tuple[object, ...]:
    null_cls = em_mod.NullToken
    lit_cls = em_mod.LiteralToken
    esc_cls = em_mod.EscapeToken
    noop_cls = (em_mod.CommentToken, em_mod.WhitespaceToken)
    ctrl_cls = em_mod.ControlToken

    out: list[object] = []
    text_parts: list[str] = []

    def _flush_text() -> None:
        if text_parts:
            merged = text_parts[0] if len(text_parts) == 1 else "".join(text_parts)
            text_parts.clear()
            if merged:
                out.append(_FastTextToken(merged))

    for tok in tokens:
        t = type(tok)
        if t is null_cls:
            text_parts.append(tok.data)
            continue
        if t is lit_cls:
            text_parts.append(tok.first)
            continue
        if t is esc_cls:
            text_parts.append(tok.code)
            continue
        if t in noop_cls:
            continue
        _flush_text()
        if t is ctrl_cls and getattr(tok, "kind", None) == "primary":
            ctype = tok.type
            if ctype == "if":
                try:
                    info = tok.build(["elif", "else"])
                    else_toks = info.pop()[1] if info[-1][0].type == "else" else None
                    if info and all(sec.type in ("if", "elif") for sec, _ in info):
                        tok._fast_branches = tuple(
                            (sec.rest, _optimize_tokens(sub, em_mod)) for sec, sub in info
                        )
                        tok._fast_else = _optimize_tokens(else_toks, em_mod) if else_toks else ()
                        tok._fast_kind = "if"
                except Exception:
                    pass
            elif ctype == "for":
                try:
                    sides = tok.IN_RE.split(tok.rest, 1)
                    if len(sides) == 2:
                        info = tok.build(["else"])
                        else_toks = info.pop()[1] if info[-1][0].type == "else" else None
                        if len(info) == 1:
                            lhs = sides[0]
                            ident = lhs.strip()
                            tok._fast_simple_var = (
                                ident
                                if (ident.isidentifier() and not keyword.iskeyword(ident))
                                else None
                            )
                            tok._fast_lhs = lhs
                            tok._fast_seq = sides[1]
                            tok._fast_body = _optimize_tokens(info[0][1], em_mod)
                            tok._fast_else = _optimize_tokens(else_toks, em_mod) if else_toks else ()
                            tok._fast_kind = "for"
                except Exception:
                    pass
            elif ctype == "while":
                try:
                    info = tok.build(["else"])
                    else_toks = info.pop()[1] if info[-1][0].type == "else" else None
                    if len(info) == 1:
                        tok._fast_test = tok.rest
                        tok._fast_body = _optimize_tokens(info[0][1], em_mod)
                        tok._fast_else = _optimize_tokens(else_toks, em_mod) if else_toks else ()
                        tok._fast_kind = "while"
                except Exception:
                    pass
        out.append(tok)
    _flush_text()
    return tuple(out)


def _patch_rosidl_template_mod(mod, em_mod) -> None:
    if getattr(mod, "_drdds_tpl_patched", False) or getattr(mod, "em_has_configuration", False):
        return
    if not (
        hasattr(mod, "get_template_path")
        and hasattr(mod, "expand_template")
        and hasattr(mod, "_expand_template")
        and hasattr(mod, "_add_helper_functions")
    ):
        return

    from io import StringIO

    path_cache: dict[tuple[tuple[pathlib.Path, ...], str], pathlib.Path] = {}
    tpl_text_cache: dict[pathlib.Path, str] = {}
    known_dirs: set[str] = set()
    em_options = {em_mod.BUFFERED_OPT: True, em_mod.RAW_OPT: True}
    orig_get_template_path = mod.get_template_path

    def _fast_get_template_path(template_name):
        key = (tuple(mod.template_prefix_path), str(template_name))
        res = path_cache.get(key)
        if res is None:
            res = orig_get_template_path(template_name)
            path_cache[key] = res
        return res

    def _read_tpl_text(template_path: pathlib.Path) -> str:
        txt = tpl_text_cache.get(template_path)
        if txt is None:
            with template_path.open("r") as h:
                txt = h.read()
            tpl_text_cache[template_path] = txt
        return txt

    def _fast_expand_template(
        template_name, data, output_file, minimum_timestamp=None,
        template_basepath=None, post_process_callback=None,
    ):
        if template_basepath is None:
            template_name = pathlib.Path(template_name)
            template_basepath = template_name.parent
            template_name = template_name.name

        mod.template_prefix_path.append(template_basepath)
        output = StringIO()
        interp = em_mod.Interpreter(output=output, options=dict(em_options))
        mod.interpreter = interp

        data = dict(data)
        mod._add_helper_functions(data)
        data["TEMPLATE"] = _fast_nested_expand_template

        try:
            template_path = _fast_get_template_path(template_name)
            if interp.hooks:
                with template_path.open("r") as h:
                    template_content = h.read()
                    interp.invoke("beforeFile", name=template_name, file=h, locals=data)
            else:
                template_content = _read_tpl_text(template_path)
            interp.string(template_content, template_path, locals=data)
            if interp.hooks:
                interp.invoke("afterFile")
        except Exception as e:
            if os.path.exists(output_file):
                os.remove(output_file)
            print(
                f"{e.__class__.__name__} when expanding '{template_name}' into '{output_file}': {e}",
                file=sys.stderr,
            )
            raise
        finally:
            mod.template_prefix_path.pop()

        content = output.getvalue()
        interp.shutdown()

        if post_process_callback:
            content = post_process_callback(content)

        if os.path.exists(output_file):
            timestamp = os.path.getmtime(output_file)
            if minimum_timestamp is None or timestamp > minimum_timestamp:
                with open(output_file, "r", encoding="utf-8") as h:
                    if h.read() == content:
                        return
        else:
            parent = os.path.dirname(output_file)
            if parent and parent not in known_dirs:
                try:
                    os.makedirs(parent)
                except FileExistsError:
                    pass
                known_dirs.add(parent)

        try:
            with open(output_file, "w", encoding="utf-8") as h:
                h.write(content)
        except FileNotFoundError:
            parent = os.path.dirname(output_file)
            if parent:
                os.makedirs(parent, exist_ok=True)
                known_dirs.add(parent)
            with open(output_file, "w", encoding="utf-8") as h:
                h.write(content)

    def _fast_nested_expand_template(template_name, **kwargs):
        interp = mod.interpreter
        template_path = _fast_get_template_path(template_name)
        mod._add_helper_functions(kwargs)
        kwargs["TEMPLATE"] = _fast_nested_expand_template
        if interp.hooks:
            with template_path.open("r") as h:
                interp.invoke("beforeInclude", name=str(template_path), file=h, locals=kwargs)
                content = h.read()
        else:
            content = _read_tpl_text(template_path)
        try:
            interp.string(content, template_path, locals=kwargs)
        except Exception as e:
            print(f"{e.__class__.__name__} in template '{template_path}': {e}", file=sys.stderr)
            raise
        if interp.hooks:
            interp.invoke("afterInclude")

    mod.get_template_path = _fast_get_template_path
    mod.expand_template = _fast_expand_template
    mod._expand_template = _fast_nested_expand_template
    mod._drdds_tpl_patched = True


def _install_em_cache() -> None:
    try:
        import em
    except Exception:
        return

    if not (
        hasattr(em, "Interpreter")
        and hasattr(em.Interpreter, "parse")
        and hasattr(em.Interpreter, "evaluate")
        and hasattr(em.Interpreter, "execute")
    ):
        return

    tok_cache: dict[tuple[str, str], tuple[object, ...]] = {}
    eval_cache: dict[str, object] = {}
    exec_cache: dict[str, object] = {}
    ident_cache: dict[str, str | None] = {}
    tokenize_cache: dict[str, object] = {}

    orig_parse = em.Interpreter.parse
    orig_eval = em.Interpreter.evaluate
    orig_exec = em.Interpreter.execute
    orig_ctrl_run = em.ControlToken.run
    orig_tokenize = em.Interpreter.tokenize
    ContinueFlow = em.ContinueFlow
    BreakFlow = em.BreakFlow

    def _fast_parse(self, scanner, locals=None):
        if (
            not self.hooks
            and getattr(scanner, "pointer", -1) == 0
            and getattr(scanner, "lock", -1) == 0
        ):
            key = (scanner.prefix, scanner.buffer)
            tokens = tok_cache.get(key)
            if tokens is None:
                buf = []
                while True:
                    tok = scanner.one()
                    if tok is None:
                        break
                    buf.append(tok)
                tokens = _optimize_tokens(buf, em)
                tok_cache[key] = tokens
            else:
                scanner.pointer = len(scanner.buffer)
            for tok in tokens:
                tok.run(self, locals)
            return None
        return orig_parse(self, scanner, locals)

    def _fast_ctrl_run(self, interpreter, locals):
        fk = getattr(self, "_fast_kind", None)
        if fk is None or interpreter.hooks:
            return orig_ctrl_run(self, interpreter, locals)
        if fk == "if":
            for cond, subtokens in self._fast_branches:
                if interpreter.evaluate(cond, locals):
                    for tok in subtokens:
                        tok.run(interpreter, locals)
                    return None
            else_toks = self._fast_else
            if else_toks:
                for tok in else_toks:
                    tok.run(interpreter, locals)
            return None
        if fk == "for":
            seq = interpreter.evaluate(self._fast_seq, locals)
            simple_var = self._fast_simple_var
            lhs = self._fast_lhs
            body = self._fast_body
            ran_break = False
            for element in seq:
                if simple_var is not None:
                    if locals is None:
                        interpreter.globals[simple_var] = element
                    else:
                        locals[simple_var] = element
                else:
                    interpreter.assign(lhs, element, locals)
                try:
                    for tok in body:
                        tok.run(interpreter, locals)
                except ContinueFlow:
                    continue
                except BreakFlow:
                    ran_break = True
                    break
            if not ran_break:
                else_toks = self._fast_else
                if else_toks:
                    for tok in else_toks:
                        tok.run(interpreter, locals)
            return None
        if fk == "while":
            test_code = self._fast_test
            body = self._fast_body
            at_least_once = False
            while True:
                try:
                    if not interpreter.evaluate(test_code, locals):
                        break
                    at_least_once = True
                    for tok in body:
                        tok.run(interpreter, locals)
                except ContinueFlow:
                    continue
                except BreakFlow:
                    break
            if not at_least_once:
                else_toks = self._fast_else
                if else_toks:
                    for tok in else_toks:
                        tok.run(interpreter, locals)
            return None
        return orig_ctrl_run(self, interpreter, locals)

    def _fast_eval(self, expression, locals=None):
        if expression in ("1", "True"):
            return True
        if expression in ("0", "False"):
            return False
        if self.hooks:
            return orig_eval(self, expression, locals)
        ident = ident_cache.get(expression, False)
        if ident is False:
            stripped = expression.strip()
            ident = stripped if (stripped.isidentifier() and not keyword.iskeyword(stripped)) else None
            ident_cache[expression] = ident
        if ident is not None:
            if locals is not None and ident in locals:
                return locals[ident]
            if ident in self.globals:
                return self.globals[ident]
        code = eval_cache.get(expression)
        if code is None:
            try:
                code = compile(expression.strip(), "<em-eval>", "eval")
            except Exception:
                return orig_eval(self, expression, locals)
            eval_cache[expression] = code
        self.push()
        try:
            if locals is not None:
                return eval(code, self.globals, locals)
            return eval(code, self.globals)
        finally:
            self.pop()

    def _fast_exec(self, statements, locals=None):
        if self.hooks:
            return orig_exec(self, statements, locals)
        code = exec_cache.get(statements)
        if code is None:
            try:
                s = statements.replace("\r", "") if "\r" in statements else statements
                if "\n" not in s:
                    s = s.strip()
                code = compile(s, "<em-exec>", "exec")
            except Exception:
                return orig_exec(self, statements, locals)
            exec_cache[statements] = code
        self.push()
        try:
            exec(code, self.globals, locals)
        finally:
            self.pop()

    def _fast_tokenize(self, name):
        res = tokenize_cache.get(name)
        if res is None:
            res = orig_tokenize(self, name)
            tokenize_cache[name] = res
        return res

    em.Interpreter.parse = _fast_parse
    em.Interpreter.evaluate = _fast_eval
    em.Interpreter.execute = _fast_exec
    em.ControlToken.run = _fast_ctrl_run
    em.Interpreter.tokenize = _fast_tokenize

    for mod_name in ("rosidl_pycommon", "rosidl_cmake"):
        mod = sys.modules.get(mod_name)
        if mod is not None:
            _patch_rosidl_template_mod(mod, em)


_FAST_IDL_TOKEN_RE = re.compile(
    r"""
    [ \t\r\n]+
    | //[^\n]*
    | /\*[\s\S]*?\*/
    | ^\#[ \t]*include[ \t]+"([^"\n]+)"
    | ::
    | ([A-Za-z_][A-Za-z0-9_]*)
    | ([0-9]+)
    | ("(?:\\.|[^"\\])*")
    | ([{};(),\[\]<>=@])
    | (.)
    """,
    re.M | re.X,
)


class _FastParseFallback(Exception):
    pass


_ESCAPE_MAP = {
    '"': '"',
    "'": "'",
    "\\": "\\",
    "n": "\n",
    "r": "\r",
    "t": "\t",
    "b": "\b",
    "f": "\f",
}


def _decode_idl_string(tok: str) -> str:
    raw = tok[1:-1]
    if "\\" not in raw:
        return raw
    out: list[str] = []
    i = 0
    n = len(raw)
    while i < n:
        ch = raw[i]
        if ch != "\\":
            out.append(ch)
            i += 1
            continue
        if i + 1 >= n:
            raise _FastParseFallback("trailing backslash")
        nxt = raw[i + 1]
        if nxt in _ESCAPE_MAP:
            out.append(_ESCAPE_MAP[nxt])
            i += 2
        else:
            raise _FastParseFallback(f"unsupported escape \\{nxt}")
    return "".join(out)


def _tokenize_idl(text: str) -> list[tuple[str, str]]:
    tokens: list[tuple[str, str]] = []
    for m in _FAST_IDL_TOKEN_RE.finditer(text):
        inc, ident, num, s, punct, bad = m.groups()
        if inc is not None:
            tokens.append(("INCLUDE", inc))
        elif ident is not None:
            tokens.append(("IDENT", ident))
        elif num is not None:
            tokens.append(("INT", num))
        elif s is not None:
            tokens.append(("STRING", s))
        elif punct is not None:
            tokens.append((punct, punct))
        elif m.group(0).startswith("::"):
            tokens.append(("::", "::"))
        elif bad is not None:
            raise _FastParseFallback(f"unexpected char {bad!r}")
    return tokens


def _fast_parse_idl_file(locator, rdef) -> object:
    abs_p = str(locator.get_absolute_path())
    with open(abs_p, "r", encoding="utf-8") as fh:
        text = fh.read()
    toks = _tokenize_idl(text)
    pos = 0
    n = len(toks)
    content = rdef.IdlContent()
    typedefs: dict[str, object] = {}
    basic_types = getattr(
        rdef,
        "BASIC_TYPES",
        (
            "short", "unsigned short", "long", "unsigned long",
            "long long", "unsigned long long", "float", "double",
            "long double", "char", "wchar", "boolean", "octet",
            "int8", "uint8", "int16", "uint16", "int32", "uint32",
            "int64", "uint64",
        ),
    )

    def peek(offset: int = 0) -> tuple[str, str]:
        idx = pos + offset
        return toks[idx] if idx < n else ("EOF", "")

    def consume(expected_kind: str | None = None) -> tuple[str, str]:
        nonlocal pos
        if pos >= n:
            raise _FastParseFallback("unexpected EOF")
        k, v = toks[pos]
        if expected_kind is not None and k != expected_kind:
            raise _FastParseFallback(f"expected {expected_kind}, got {k} ({v})")
        pos += 1
        return k, v

    def parse_annotations() -> list[object]:
        annots: list[object] = []
        while peek()[0] == "@":
            consume("@")
            _, aname = consume("IDENT")
            if aname != "verbatim":
                raise _FastParseFallback(f"unsupported annotation @{aname}")
            consume("(")
            val: dict[str, str] = {}
            while peek()[0] != ")":
                _, k = consume("IDENT")
                consume("=")
                parts: list[str] = []
                while peek()[0] == "STRING":
                    parts.append(_decode_idl_string(consume("STRING")[1]))
                if not parts:
                    raise _FastParseFallback("expected string value in @verbatim")
                val[k] = "".join(parts)
                if peek()[0] == ",":
                    consume(",")
                elif peek()[0] != ")":
                    raise _FastParseFallback(f"unexpected token in annotation: {peek()}")
            consume(")")
            annots.append(rdef.Annotation(aname, val))
        return annots

    def parse_type_spec() -> object:
        k, v = consume("IDENT")
        if v == "sequence":
            consume("<")
            elem_type = parse_type_spec()
            if peek()[0] == ",":
                consume(",")
                max_sz = int(consume("INT")[1])
                consume(">")
                return rdef.BoundedSequence(elem_type, max_sz)
            consume(">")
            return rdef.UnboundedSequence(elem_type)
        if v == "string":
            if peek()[0] == "<":
                consume("<")
                max_len = int(consume("INT")[1])
                consume(">")
                return rdef.BoundedString(max_len)
            return rdef.UnboundedString()
        if peek()[0] == "::":
            parts = [v]
            while peek()[0] == "::":
                consume("::")
                parts.append(consume("IDENT")[1])
            return rdef.NamespacedType(parts[:-1], parts[-1])
        if v in typedefs:
            return copy.deepcopy(typedefs[v])
        # Handle two-word IDL basic types if encountered
        if v == "unsigned" and peek()[0] == "IDENT" and peek()[1] in ("short", "long"):
            v = f"unsigned {consume('IDENT')[1]}"
            if v == "unsigned long" and peek()[0] == "IDENT" and peek()[1] == "long":
                consume("IDENT")
                v = "unsigned long long"
        elif v == "long" and peek()[0] == "IDENT" and peek()[1] in ("long", "double"):
            v = f"long {consume('IDENT')[1]}"
        if v in basic_types:
            return rdef.BasicType(v)
        raise _FastParseFallback(f"unsupported type {v!r}")

    def parse_scope(namespaces: list[str], is_top: bool = False) -> None:
        pending_req: dict[str, object] = {}
        while pos < n:
            k, v = peek()
            if not is_top and k == "}":
                break
            if is_top and k == "INCLUDE":
                consume("INCLUDE")
                content.elements.append(rdef.Include(v))
                continue
            annots = parse_annotations()
            k, v = peek()
            if k != "IDENT":
                if annots:
                    raise _FastParseFallback(f"dangling annotations before {k}")
                break
            if v == "module":
                if annots:
                    raise _FastParseFallback("annotated module")
                consume("IDENT")
                _, mod_name = consume("IDENT")
                consume("{")
                parse_scope(namespaces + [mod_name], is_top=False)
                consume("}")
                consume(";")
            elif v == "typedef":
                if annots:
                    raise _FastParseFallback("annotated typedef")
                consume("IDENT")
                base_t = parse_type_spec()
                _, alias = consume("IDENT")
                if peek()[0] == "[":
                    consume("[")
                    arr_sz = int(consume("INT")[1])
                    consume("]")
                    typedefs[alias] = rdef.Array(base_t, arr_sz)
                else:
                    typedefs[alias] = base_t
                consume(";")
            elif v == "struct":
                consume("IDENT")
                _, st_name = consume("IDENT")
                consume("{")
                members: list[object] = []
                while peek()[0] != "}":
                    m_annots = parse_annotations()
                    m_type = parse_type_spec()
                    _, m_name = consume("IDENT")
                    if peek()[0] == "[":
                        consume("[")
                        arr_sz = int(consume("INT")[1])
                        consume("]")
                        m_type = rdef.Array(m_type, arr_sz)
                    consume(";")
                    m = rdef.Member(m_type, m_name)
                    if m_annots:
                        m.annotations.extend(m_annots)
                    members.append(m)
                consume("}")
                consume(";")
                st = rdef.Structure(
                    rdef.NamespacedType(list(namespaces), st_name),
                    members=members,
                )
                if annots:
                    st.annotations.extend(annots)
                if namespaces and namespaces[-1] == "srv" and st_name.endswith("_Request"):
                    base_srv = st_name[: -len("_Request")]
                    if base_srv in pending_req:
                        raise _FastParseFallback("duplicate srv request")
                    pending_req[base_srv] = st
                elif namespaces and namespaces[-1] == "srv" and st_name.endswith("_Response"):
                    base_srv = st_name[: -len("_Response")]
                    req_st = pending_req.pop(base_srv, None)
                    if req_st is None:
                        raise _FastParseFallback("unpaired srv response")
                    content.elements.append(
                        rdef.Service(
                            rdef.NamespacedType(list(namespaces), base_srv),
                            rdef.Message(req_st),
                            rdef.Message(st),
                        )
                    )
                else:
                    content.elements.append(rdef.Message(st))
            else:
                raise _FastParseFallback(f"unsupported keyword {v!r}")
        if pending_req:
            raise _FastParseFallback("unpaired srv request")

    parse_scope([], is_top=True)
    if pos != n:
        raise _FastParseFallback("trailing tokens")
    return rdef.IdlFile(locator, content)


def _install_idl_cache_and_prewarm(
    idl_entries: list[tuple[str, str]], max_workers: int = 1
) -> None:
    import rosidl_parser.definition as rdef
    import rosidl_parser.parser as rparser

    orig_parse = rparser.parse_idl_file
    cache: dict[str, object] = {}

    # Reuse these canonical paths in every child. The common case is an
    # absolute input path. Relative locators depend on the child's cwd.
    canonical: dict[str, str] = {}
    unique_entries: list[tuple[str, str, str]] = []
    seen_abs: set[str] = set()
    for base, rel in idl_entries:
        loc = rdef.IdlLocator(base, rel)
        path = str(loc.get_absolute_path())
        abs_p = os.path.realpath(path)
        if os.path.isabs(path):
            canonical[path] = abs_p
        if abs_p not in seen_abs and os.path.exists(abs_p):
            seen_abs.add(abs_p)
            unique_entries.append((base, rel, abs_p))

    fallback_entries: list[tuple[str, str, str]] = []
    for base, rel, abs_p in unique_entries:
        loc = rdef.IdlLocator(base, rel)
        try:
            cache[abs_p] = _fast_parse_idl_file(loc, rdef).content
        except _FastParseFallback:
            fallback_entries.append((base, rel, abs_p))

    if fallback_entries:
        nw = min(max_workers, len(fallback_entries), 6) if len(fallback_entries) >= 4 else 1
        if nw >= 2:
            rparser.parse_idl_string("module w { struct S { long x; }; };")
            chunks = [fallback_entries[i::nw] for i in range(nw) if fallback_entries[i::nw]]
            sel = selectors.DefaultSelector()
            pids: list[int] = []
            bufs: dict[int, list[bytes]] = {}
            open_read_fds: list[int] = []
            try:
                for ch in chunks:
                    r_fd, w_fd = os.pipe()
                    pid = os.fork()
                    if pid == 0:
                        os.close(r_fd)
                        for fd in open_read_fds:
                            os.close(fd)
                        code = 0
                        try:
                            out = {}
                            for base, rel, abs_p in ch:
                                loc = rdef.IdlLocator(base, rel)
                                out[abs_p] = orig_parse(loc).content
                            payload = pickle.dumps(out, protocol=pickle.HIGHEST_PROTOCOL)
                            view = memoryview(payload)
                            written = 0
                            while written < len(payload):
                                written += os.write(w_fd, view[written:])
                        except Exception:
                            traceback.print_exc()
                            code = 1
                        finally:
                            os.close(w_fd)
                        os._exit(code)
                    os.close(w_fd)
                    os.set_blocking(r_fd, False)
                    open_read_fds.append(r_fd)
                    pids.append(pid)
                    bufs[r_fd] = []
                    sel.register(r_fd, selectors.EVENT_READ)

                while sel.get_map():
                    for key, _ in sel.select():
                        fd = key.fd
                        while True:
                            try:
                                data = os.read(fd, 65536)
                            except BlockingIOError:
                                break
                            if not data:
                                sel.unregister(fd)
                                os.close(fd)
                                break
                            bufs[fd].append(data)
            finally:
                sel.close()

            for pid in pids:
                _, status = os.waitpid(pid, 0)
                if os.WIFSIGNALED(status) or os.WEXITSTATUS(status) != 0:
                    raise RuntimeError(f"Parallel IDL parse worker failed (status={status})")

            for fd in open_read_fds:
                cache.update(pickle.loads(b"".join(bufs[fd])))
        else:
            for base, rel, abs_p in fallback_entries:
                loc = rdef.IdlLocator(base, rel)
                cache[abs_p] = orig_parse(loc).content

    def cached_parse_idl_file(locator, png_file=None):
        if png_file is None:
            path = str(locator.get_absolute_path())
            key = canonical.get(path) or os.path.realpath(path)
            content = cache.get(key)
            if content is None:
                try:
                    idl_file = _fast_parse_idl_file(locator, rdef)
                except _FastParseFallback:
                    idl_file = orig_parse(locator)
                cache[key] = idl_file.content
                return idl_file
            return rdef.IdlFile(locator, copy.deepcopy(content))
        return orig_parse(locator, png_file=png_file)

    rparser.parse_idl_file = cached_parse_idl_file

    # Pre-import heavy ROSIDL runtime modules AFTER patching parse_idl_file and BEFORE os.fork()
    warnings.filterwarnings("ignore", category=UserWarning, module="rosidl_cmake")
    for mod in ("em", "rosidl_cmake", "rosidl_pycommon"):
        try:
            __import__(mod)
        except Exception:
            pass
    _install_em_cache()


def _run_job_in_child(job: dict, pin_cpu: int | None = None) -> int:
    pid = os.fork()
    if pid == 0:
        if pin_cpu is not None:
            _set_affinity_safe({pin_cpu})
        code = 1
        try:
            os.chdir(job["cwd"])
            sys.argv = [job["script"]] + job["cli_args"]
            runpy.run_path(job["script"], run_name="__main__")
            code = 0
        except SystemExit as exc:
            code = exc.code if isinstance(exc.code, int) else (0 if exc.code is None else 1)
        except Exception:
            traceback.print_exc()
            code = 1
        # Finalize each backend's own files while other generators are running.
        # A failed post-process must also fail this job and prevent the stamp.
        if code == 0:
            try:
                if job["name"] == "rosidl_generator_c":
                    _make_description_c_unity_safe(job)
                elif job.get("fwd_hdr"):
                    _generate_introspection_cpp_fwd(job, job["fwd_hdr"])
            except Exception:
                traceback.print_exc()
                code = 1
        sys.stdout.flush()
        sys.stderr.flush()
        os._exit(code)
    return pid


def _wait_pids(pids: dict[int, str]) -> None:
    while pids:
        pid, status = os.waitpid(-1, 0)
        name = pids.pop(pid, "unknown")
        if os.WIFSIGNALED(status):
            raise RuntimeError(f"ROSIDL job {name} died with signal {os.WTERMSIG(status)}")
        rc = os.WEXITSTATUS(status)
        if rc != 0:
            raise RuntimeError(f"ROSIDL job {name} failed with exit code {rc}")


def _run_jobs_dag(
    wave1: list[dict],
    wave2: list[dict],
    max_workers: int,
    slot_cpus: list[int] | None = None,
) -> None:
    """Overlap Wave 1 with independent Wave 2 jobs; unblock dependent Wave 2 jobs once Wave 1 finishes."""
    if not wave1 and not wave2:
        return
    priority = {
        "rosidl_generator_type_description": 0,
        "rosidl_generator_py": 1,
        "rosidl_generator_c": 2,
        "rosidl_typesupport_fastrtps_c": 3,
        "rosidl_typesupport_fastrtps_cpp": 4,
        "rosidl_generator_cpp": 5,
        "rosidl_typesupport_introspection_c": 6,
        "rosidl_typesupport_introspection_cpp": 7,
    }
    key_fn = lambda j: (priority.get(j["name"], 20), j["name"])
    ready: list[dict] = sorted(
        list(wave1) + [j for j in wave2 if not j.get("needs_wave1")],
        key=key_fn,
    )
    blocked: list[dict] = sorted(
        [j for j in wave2 if j.get("needs_wave1")],
        key=key_fn,
    )
    if not wave1:
        ready.extend(blocked)
        ready.sort(key=key_fn)
        blocked.clear()

    wave1_remaining = len(wave1)
    free_slots: list[int] = list(slot_cpus) if slot_cpus else []
    eff_limit = min(max_workers, len(free_slots)) if slot_cpus else max_workers
    eff_limit = max(eff_limit, 1)
    running: dict[int, tuple[str, int, int | None]] = {}

    while ready or running:
        while ready and len(running) < eff_limit:
            job = ready.pop(0)
            slot = free_slots.pop(0) if free_slots else None
            pid = _run_job_in_child(job, pin_cpu=slot)
            running[pid] = (job["name"], job["wave"], slot)
        if not running:
            break
        pid, status = os.waitpid(-1, 0)
        name, wv, slot = running.pop(pid, ("unknown", 0, None))
        if slot is not None:
            free_slots.append(slot)
        if os.WIFSIGNALED(status) or os.WEXITSTATUS(status) != 0:
            _wait_pids({p: n for p, (n, _, _) in running.items()})
            raise RuntimeError(f"ROSIDL job {name} failed (status={status})")
        if wv == 1:
            wave1_remaining -= 1
            if wave1_remaining == 0 and blocked:
                ready.extend(blocked)
                ready.sort(key=key_fn)
                blocked.clear()


def _detail_files(job: dict, suffix: str):
    # Follow the backend's current input list, excluding stale outputs left
    # behind by removed interfaces. Use the same IDL naming rule as ROSIDL.
    try:
        from rosidl_pycommon import convert_camel_case_to_lower_case_underscore as snake
    except ImportError:  # Foxy and Humble
        from rosidl_cmake import convert_camel_case_to_lower_case_underscore as snake

    for item in job["idl_tuples"]:
        rel = item.rsplit(":", 1)[1]
        folder, filename = os.path.split(rel)
        stem = snake(os.path.splitext(filename)[0])
        yield os.path.join(job["output_dir"], folder, "detail", stem + suffix)


def _generate_introspection_cpp_fwd(job: dict, out_path: str) -> None:
    struct_incs: set[str] = set()
    spec_types: set[str] = set()
    inc_re = re.compile(r'^#include\s+"(drdds/(?:msg|srv)/detail/[^"]+__struct\.hpp)"', re.M)
    spec_re = re.compile(
        r"template<>\s*ROSIDL_TYPESUPPORT_INTROSPECTION_CPP_PUBLIC\s+"
        r"const\s+rosidl_message_type_support_t\s*\*\s*"
        r"get_message_type_support_handle<([^>\n]+)>\(\s*\)"
    )

    for fp in _detail_files(job, "__type_support.cpp"):
        with open(fp, encoding="utf-8") as fh:
            txt = fh.read()
        struct_incs.update(inc_re.findall(txt))
        spec_types.update(tp.strip() for tp in spec_re.findall(txt))

    lines = [
        "#pragma once",
        '#include "rosidl_typesupport_introspection_cpp/visibility_control.h"',
        '#include "rosidl_typesupport_introspection_cpp/message_type_support_decl.hpp"',
    ]
    for inc in sorted(struct_incs):
        lines.append(f'#include "{inc}"')
    lines.append("namespace rosidl_typesupport_introspection_cpp {")
    for tp in sorted(spec_types):
        lines.append(
            f"template<> ROSIDL_TYPESUPPORT_INTROSPECTION_CPP_PUBLIC "
            f"const rosidl_message_type_support_t * get_message_type_support_handle<{tp}>();"
        )
    lines.append("}")
    new_txt = "\n".join(lines) + "\n"

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    if os.path.exists(out_path) and open(out_path, "r", encoding="utf-8").read() == new_txt:
        return
    with open(out_path, "w", encoding="utf-8") as fh:
        fh.write(new_txt)


_STATIC_DEF_RE = re.compile(
    r"^static\s+(?:const\s+)?[A-Za-z0-9_]+\s+(?:\*\s*)*([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[[^\]]*\])?\s*(?:=|\()",
    re.M,
)
_C_TOKEN_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/|(?:->|\.)\s*[A-Za-z_][A-Za-z0-9_]*|\b([A-Za-z_][A-Za-z0-9_]*)\b'
)


def _make_description_c_unity_safe(job: dict) -> None:
    """Disambiguate file-scope static globals in *__description.c for safe Unity builds."""
    # Foxy and Humble do not emit type descriptions.
    if not job.get("needs_wave1"):
        return
    desc_files = sorted(_detail_files(job, "__description.c"))
    for idx, fp in enumerate(desc_files):
        with open(fp, encoding="utf-8") as fh:
            txt = fh.read()
        if txt.startswith("/* drdds-unity-safe */"):
            continue
        static_names = set(_STATIC_DEF_RE.findall(txt))
        if not static_names:
            continue
        suffix = f"__u{idx}"

        def _repl(m: re.Match[str]) -> str:
            ident = m.group(1)
            if ident is not None and ident in static_names:
                return f"{ident}{suffix}"
            return m.group(0)

        new_txt = "/* drdds-unity-safe */\n" + _C_TOKEN_RE.sub(_repl, txt)
        if new_txt != txt:
            with open(fp, "w", encoding="utf-8") as fh:
                fh.write(new_txt)


def _sync_stamp(stamp_path: str, input_files: set[str]) -> None:
    max_in_ns = 0
    for f in input_files:
        try:
            st = os.stat(f)
            if st.st_mtime_ns > max_in_ns:
                max_in_ns = st.st_mtime_ns
        except OSError:
            pass

    stamp_ns = max(time.time_ns(), max_in_ns + 1_000_000)

    os.makedirs(os.path.dirname(os.path.abspath(stamp_path)), exist_ok=True)
    with open(stamp_path, "w", encoding="utf-8") as fh:
        fh.write(f"ok {stamp_ns}\n")
    os.utime(stamp_path, ns=(stamp_ns, stamp_ns))


def _detect_job_limit() -> int | None:
    raw = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", "").strip()
    if raw.isdigit() and int(raw) > 0:
        return int(raw)
    mf = os.environ.get("MAKEFLAGS", "")
    m = re.search(r"(?:^|\s)-j\s*([0-9]+)\b", mf)
    if m and int(m.group(1)) > 0:
        return int(m.group(1))
    return None


def _render_struct_idl(msg, emit_const_comments: bool = True) -> str:
    from rosidl_adapter.msg import (
        get_idl_type,
        string_to_idl_string_literal,
        to_idl_literal,
    )

    def _idl_type_id(idl_type: str) -> str:
        return (
            idl_type.replace("::", "__")
            .replace("<", "__")
            .replace(">", "")
            .replace("[", "__")
            .replace("]", "")
        )

    out: list[str] = []
    typedefs: dict[str, str] = {}
    for field in msg.fields:
        idl_type = get_idl_type(field.type)
        if field.type.is_fixed_size_array():
            base_type = idl_type.split("[", 1)[0]
            base_id = base_type.replace("::", "__")
            if base_id != base_type:
                if base_id not in typedefs:
                    typedefs[base_id] = base_type
                else:
                    assert typedefs[base_id] == base_type
            arr_id = f"{_idl_type_id(idl_type)}[{field.type.array_size}]"
            if arr_id not in typedefs:
                typedefs[arr_id] = base_id
            else:
                assert typedefs[arr_id] == base_id

    for k, v in typedefs.items():
        out.append(f"    typedef {v} {k};\n")

    if msg.constants:
        out.append(f"    module {msg.msg_name}_Constants {{\n")
        for constant in msg.constants:
            if emit_const_comments and constant.annotations.get("comment", []):
                comments = constant.annotations["comment"]
                out.append('      @verbatim (language="comment", text=')
                for i, line in enumerate(comments):
                    out.append(f"\n        {string_to_idl_string_literal(line)}")
                    if i < len(comments) - 1:
                        out.append(' "\\n"')
                out.append(")\n")
            c_type = get_idl_type(constant.type)
            out.append(
                f"      const {c_type} {constant.name} = {to_idl_literal(c_type, constant.value)};\n"
            )
        out.append("    };\n")

    msg_comments = msg.annotations.get("comment", [])
    if msg_comments:
        out.append('    @verbatim (language="comment", text=')
        for i, line in enumerate(msg_comments):
            out.append(f"\n      {string_to_idl_string_literal(line)}")
            if i < len(msg_comments) - 1:
                out.append(' "\\n"')
        out.append(")\n")

    out.append(f"    struct {msg.msg_name} {{\n")
    if msg.fields:
        for i, field in enumerate(msg.fields):
            if i > 0:
                out.append("\n")
            f_comments = field.annotations.get("comment", [])
            if f_comments:
                out.append('      @verbatim (language="comment", text=')
                for j, line in enumerate(f_comments):
                    out.append(f"\n        {string_to_idl_string_literal(line)}")
                    if j < len(f_comments) - 1:
                        out.append(' "\\n"')
                out.append(")\n")
            if field.default_value is not None:
                out.append(
                    f"      @default (value={to_idl_literal(get_idl_type(field.type), field.default_value)})\n"
                )
            if "unit" in field.annotations:
                out.append(
                    f"      @unit (value={string_to_idl_string_literal(field.annotations['unit'])})\n"
                )
            idl_type = get_idl_type(field.type)
            if field.type.is_fixed_size_array():
                idl_type = _idl_type_id(idl_type)
            out.append(f"      {idl_type} {field.name};\n")
    else:
        out.append("      uint8 structure_needs_at_least_one_member;\n")
    out.append("    };\n")
    return "".join(out)


def _direct_convert_to_idl(
    package_dir,
    package_name: str,
    input_file,
    output_dir,
    emit_const_comments: bool,
):
    from rosidl_adapter.msg import get_include_file, parse_message_string
    from rosidl_adapter.srv import parse_service_string

    rel_posix = input_file.as_posix()
    suffix = input_file.suffix
    abs_in = package_dir / input_file
    out_file = output_dir / input_file.with_suffix(".idl")

    if suffix == ".msg":
        content = abs_in.read_text(encoding="utf-8")
        msg = parse_message_string(package_name, input_file.stem, content)
        incs = sorted(
            {
                inc
                for inc in (get_include_file(f.type) for f in msg.fields)
                if inc is not None
            }
        )
        header = (
            f"// generated from rosidl_adapter/resource/msg.idl.em\n"
            f"// with input from {package_name}/{rel_posix}\n"
            f"// generated code does not contain a copyright notice\n\n"
        )
        inc_blk = "".join(f'#include "{inc}"\n' for inc in incs)
        text = (
            f"{header}{inc_blk}\n"
            f"module {package_name} {{\n"
            f"  module msg {{\n"
            f"{_render_struct_idl(msg, emit_const_comments=emit_const_comments)}"
            f"  }};\n"
            f"}};\n"
        )
    elif suffix == ".srv":
        content = abs_in.read_text(encoding="utf-8")
        srv = parse_service_string(package_name, input_file.stem, content)
        incs = sorted(
            {
                inc
                for inc in (
                    get_include_file(f.type)
                    for f in (srv.request.fields + srv.response.fields)
                )
                if inc is not None
            }
        )
        header = (
            f"// generated from rosidl_adapter/resource/srv.idl.em\n"
            f"// with input from {package_name}/{rel_posix}\n"
            f"// generated code does not contain a copyright notice\n\n"
        )
        inc_blk = "".join(f'#include "{inc}"\n' for inc in incs)
        text = (
            f"{header}{inc_blk}\n"
            f"module {package_name} {{\n"
            f"  module srv {{\n"
            f"{_render_struct_idl(srv.request, emit_const_comments=emit_const_comments)}"
            f"{_render_struct_idl(srv.response, emit_const_comments=emit_const_comments)}"
            f"  }};\n"
            f"}};\n"
        )
    else:
        return None

    out_bytes = text.encode("iso-8859-1")
    try:
        if out_file.exists() and out_file.read_bytes() == out_bytes:
            return out_file
    except OSError:
        pass
    out_file.write_bytes(out_bytes)
    return out_file


def _run_adapt_wave0(
    pkg_name: str,
    args_file: str,
    out_dir_str: str,
    out_file_str: str,
    max_workers: int,
    input_files: set[str],
) -> None:
    import contextlib
    import pathlib
    import rosidl_adapter
    from rosidl_adapter import convert_to_idl

    input_files.add(os.path.abspath(args_file))
    with open(args_file, "r", encoding="utf-8") as fh:
        data = json.load(fh)
    tuples = data.get("non_idl_tuples", [])
    out_dir = pathlib.Path(out_dir_str)
    out_file = pathlib.Path(out_file_str)
    out_dir.mkdir(parents=True, exist_ok=True)
    out_file.parent.mkdir(parents=True, exist_ok=True)

    struct_tpl = pathlib.Path(rosidl_adapter.__file__).parent / "resource" / "struct.idl.em"
    emit_const_comments = True
    try:
        emit_const_comments = "constant.annotations.get('comment'" in struct_tpl.read_text(encoding="utf-8")
    except OSError:
        pass

    pairs: list[tuple[pathlib.Path, pathlib.Path]] = []
    for raw in tuples:
        basepath, rel = raw.rsplit(":", 1)
        bp = pathlib.Path(basepath)
        rp = pathlib.Path(rel)
        input_files.add(os.path.abspath(os.path.join(basepath, rel)))
        pairs.append((bp, rp))
    for parent in {rp.parent for _, rp in pairs}:
        (out_dir / parent).mkdir(parents=True, exist_ok=True)

    idl_tuples: list[tuple[pathlib.Path, pathlib.Path]] = []
    fallback_pairs: list[tuple[pathlib.Path, pathlib.Path]] = []
    for bp, rp in pairs:
        try:
            res = _direct_convert_to_idl(bp, pkg_name, rp, out_dir, emit_const_comments)
        except Exception:
            res = None
        if res is not None:
            idl_tuples.append((out_dir, res.relative_to(out_dir)))
        else:
            fallback_pairs.append((bp, rp))
            idl_tuples.append((out_dir, rp.with_suffix(".idl")))

    if fallback_pairs:
        nworkers = min(max_workers, 4, len(fallback_pairs))
        if nworkers <= 1 or len(fallback_pairs) < 6:
            with open(os.devnull, "w") as devnull, contextlib.redirect_stdout(devnull):
                for bp, rp in fallback_pairs:
                    convert_to_idl(bp, pkg_name, rp, out_dir)
        else:
            children: list[int] = []
            for wid in range(nworkers):
                pid = os.fork()
                if pid == 0:
                    code = 0
                    try:
                        with open(os.devnull, "w") as devnull, contextlib.redirect_stdout(devnull):
                            for bp, rp in fallback_pairs[wid::nworkers]:
                                convert_to_idl(bp, pkg_name, rp, out_dir)
                    except Exception as exc:
                        print(f"[drdds adapt worker {wid}] error: {exc}", file=sys.stderr)
                        code = 1
                    finally:
                        os._exit(code)
                children.append(pid)
            for pid in children:
                _, status = os.waitpid(pid, 0)
                if not os.WIFEXITED(status) or os.WEXITSTATUS(status) != 0:
                    raise RuntimeError(f"Wave 0 rosidl_adapter worker failed with status {status}")

    lines = "".join(f"{bp}:{rp}\n".replace(os.sep, "/") for bp, rp in idl_tuples)
    try:
        if out_file.exists() and out_file.read_text(encoding="utf-8") == lines:
            return
    except OSError:
        pass
    out_file.write_text(lines, encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("manifest")
    ap.add_argument("--stamp", required=True)
    ap.add_argument("--fwd-hdr", default="")
    ap.add_argument("--jobs", type=int, default=0)
    ap.add_argument("--adapt-pkg", default="")
    ap.add_argument("--adapt-args", default="")
    ap.add_argument("--adapt-out-dir", default="")
    ap.add_argument("--adapt-out-file", default="")
    args = ap.parse_args()

    try:
        avail_cpus = len(os.sched_getaffinity(0))
    except AttributeError:
        avail_cpus = os.cpu_count() or 4
    env_limit = _detect_job_limit()
    eff_cpus = min(avail_cpus, env_limit) if env_limit is not None else avail_cpus
    eff_cpus = max(eff_cpus, 1)

    pin_cpus, per_core_slots = _detect_cpu_topology()
    if pin_cpus:
        if per_core_slots:
            _set_affinity_safe({pin_cpus[0]})
        else:
            _set_affinity_safe(pin_cpus)
        if len(pin_cpus) < avail_cpus:
            eff_cpus = min(eff_cpus, len(pin_cpus))

    extra_inputs: set[str] = set()
    if args.adapt_pkg and args.adapt_args and args.adapt_out_dir and args.adapt_out_file:
        _run_adapt_wave0(
            args.adapt_pkg,
            args.adapt_args,
            args.adapt_out_dir,
            args.adapt_out_file,
            eff_cpus,
            extra_inputs,
        )

    jobs = _load_manifest(args.manifest)
    idl_entries, input_files = _collect_idl_paths(jobs)
    input_files.update(extra_inputs)
    input_files.add(os.path.abspath(args.manifest))
    input_files.add(os.path.abspath(__file__))

    wave1 = [j for j in jobs if j["wave"] == 1]
    wave2 = [j for j in jobs if j["wave"] == 2]

    max_workers = (
        args.jobs
        if args.jobs > 0
        else min(max(len(wave1) + len(wave2), 1), eff_cpus)
    )

    _install_idl_cache_and_prewarm(idl_entries, max_workers=eff_cpus)

    if args.fwd_hdr:
        for job in wave2:
            if job["name"] == "rosidl_typesupport_introspection_cpp":
                job["fwd_hdr"] = os.path.abspath(args.fwd_hdr)
    _run_jobs_dag(wave1, wave2, max_workers, slot_cpus=(pin_cpus if per_core_slots else None))
    _sync_stamp(args.stamp, input_files)
    return 0


if __name__ == "__main__":
    sys.exit(main())
