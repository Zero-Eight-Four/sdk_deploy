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
import os
import pickle
import re
import runpy
import selectors
import sys
import time
import traceback
import warnings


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
    for job in jobs:
        af = job.get("args_file")
        if not af or not os.path.exists(af):
            if job["wave"] == 2 and "--type-description-tuples" in job["cli_args"]:
                job["needs_wave1"] = True
            continue
        input_files.add(af)
        with open(af, "r", encoding="utf-8") as fh:
            data = json.load(fh)
        if job["wave"] == 2:
            job["needs_wave1"] = bool(data.get("type_description_tuples")) or (
                "--type-description-tuples" in job["cli_args"]
            )
        for item in data.get("idl_tuples", []):
            if ":" in item:
                base, rel = item.rsplit(":", 1)
                abs_p = os.path.join(base, rel)
                real_p = os.path.realpath(abs_p)
                seen_real.setdefault(real_p, (base, rel))
                input_files.add(abs_p)
        for dep in data.get("target_dependencies", []):
            if os.path.exists(dep):
                input_files.add(dep)
    return list(seen_real.values()), input_files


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

    orig_parse = em.Interpreter.parse
    orig_eval = em.Interpreter.evaluate
    orig_exec = em.Interpreter.execute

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
                tokens = tuple(buf)
                tok_cache[key] = tokens
            else:
                scanner.pointer = len(scanner.buffer)
            for tok in tokens:
                tok.run(self, locals)
            return None
        return orig_parse(self, scanner, locals)

    def _fast_eval(self, expression, locals=None):
        if expression in ("1", "True"):
            return True
        if expression in ("0", "False"):
            return False
        if self.hooks:
            return orig_eval(self, expression, locals)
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

    em.Interpreter.parse = _fast_parse
    em.Interpreter.evaluate = _fast_eval
    em.Interpreter.execute = _fast_exec


def _install_idl_cache_and_prewarm(
    idl_entries: list[tuple[str, str]], max_workers: int = 1
) -> None:
    import rosidl_parser.definition as rdef
    import rosidl_parser.parser as rparser

    orig_parse = rparser.parse_idl_file
    cache: dict[str, object] = {}

    unique_entries: list[tuple[str, str, str]] = []
    seen_abs: set[str] = set()
    for base, rel in idl_entries:
        loc = rdef.IdlLocator(base, rel)
        abs_p = os.path.realpath(str(loc.get_absolute_path()))
        if abs_p not in seen_abs and os.path.exists(abs_p):
            seen_abs.add(abs_p)
            unique_entries.append((base, rel, abs_p))

    nw = min(max_workers, len(unique_entries), 6) if len(unique_entries) >= 4 else 1
    if nw >= 2:
        # Warm lark grammar once before os.fork() so workers share it COW.
        rparser.parse_idl_string("module w { struct S { long x; }; };")
        chunks = [unique_entries[i::nw] for i in range(nw) if unique_entries[i::nw]]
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
        for base, rel, abs_p in unique_entries:
            loc = rdef.IdlLocator(base, rel)
            idl_file = orig_parse(loc)
            cache[abs_p] = idl_file.content

    def cached_parse_idl_file(locator, png_file=None):
        if png_file is None:
            key = os.path.realpath(str(locator.get_absolute_path()))
            content = cache.get(key)
            if content is None:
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


def _run_job_in_child(job: dict) -> int:
    pid = os.fork()
    if pid == 0:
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


def _run_jobs_dag(wave1: list[dict], wave2: list[dict], max_workers: int) -> None:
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
    running: dict[int, tuple[str, int]] = {}

    while ready or running:
        while ready and len(running) < max_workers:
            job = ready.pop(0)
            pid = _run_job_in_child(job)
            running[pid] = (job["name"], job["wave"])
        if not running:
            break
        pid, status = os.waitpid(-1, 0)
        name, wv = running.pop(pid, ("unknown", 0))
        if os.WIFSIGNALED(status) or os.WEXITSTATUS(status) != 0:
            _wait_pids({p: n for p, (n, _) in running.items()})
            raise RuntimeError(f"ROSIDL job {name} failed (status={status})")
        if wv == 1:
            wave1_remaining -= 1
            if wave1_remaining == 0 and blocked:
                ready.extend(blocked)
                ready.sort(key=key_fn)
                blocked.clear()


def _generate_introspection_cpp_fwd(build_dir: str, out_path: str) -> None:
    intro_dir = os.path.join(build_dir, "rosidl_typesupport_introspection_cpp")
    if not os.path.isdir(intro_dir):
        return
    struct_incs: set[str] = set()
    spec_types: set[str] = set()
    inc_re = re.compile(r'^#include\s+"(drdds/(?:msg|srv)/detail/[^"]+__struct\.hpp)"', re.M)
    spec_re = re.compile(
        r"template<>\s*ROSIDL_TYPESUPPORT_INTROSPECTION_CPP_PUBLIC\s+"
        r"const\s+rosidl_message_type_support_t\s*\*\s*"
        r"get_message_type_support_handle<([^>\n]+)>\(\s*\)"
    )

    for root, _, files in os.walk(intro_dir):
        for fn in files:
            if not fn.endswith("__type_support.cpp"):
                continue
            fp = os.path.join(root, fn)
            txt = open(fp, "r", encoding="utf-8").read()
            for m in inc_re.finditer(txt):
                struct_incs.add(m.group(1))
            for m in spec_re.finditer(txt):
                spec_types.add(m.group(1).strip())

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


def _make_description_c_unity_safe(build_dir: str) -> None:
    """Disambiguate file-scope static globals in *__description.c for safe Unity builds."""
    c_gen_dir = os.path.join(build_dir, "rosidl_generator_c")
    if not os.path.isdir(c_gen_dir):
        return
    desc_files: list[str] = []
    for root, _, files in os.walk(c_gen_dir):
        for fn in files:
            if fn.endswith("__description.c"):
                desc_files.append(os.path.join(root, fn))
    desc_files.sort()

    for idx, fp in enumerate(desc_files):
        txt = open(fp, "r", encoding="utf-8").read()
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


def _sync_stamp(stamp_path: str, input_files: set[str], build_dir: str) -> None:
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

    for entry in os.scandir(build_dir):
        if entry.is_dir() and (entry.name.startswith("rosidl_generator_") or entry.name.startswith("rosidl_typesupport_")):
            for root, _, files in os.walk(entry.path):
                for fn in files:
                    if fn.endswith("__arguments.json"):
                        continue
                    fp = os.path.join(root, fn)
                    try:
                        if os.stat(fp).st_mtime_ns < stamp_ns:
                            os.utime(fp, ns=(stamp_ns, stamp_ns))
                    except OSError:
                        pass


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("manifest")
    ap.add_argument("--stamp", required=True)
    ap.add_argument("--fwd-hdr", default="")
    ap.add_argument("--jobs", type=int, default=0)
    args = ap.parse_args()

    jobs = _load_manifest(args.manifest)
    idl_entries, input_files = _collect_idl_paths(jobs)
    input_files.add(os.path.abspath(args.manifest))
    input_files.add(os.path.abspath(__file__))

    wave1 = [j for j in jobs if j["wave"] == 1]
    wave2 = [j for j in jobs if j["wave"] == 2]

    try:
        avail_cpus = len(os.sched_getaffinity(0))
    except AttributeError:
        avail_cpus = os.cpu_count() or 4
    max_workers = args.jobs if args.jobs > 0 else min(max(len(wave2), 1), max(avail_cpus, 1))

    _install_idl_cache_and_prewarm(idl_entries, max_workers=max(avail_cpus, 1))

    _run_jobs_dag(wave1, wave2, max_workers)

    build_dir = os.path.dirname(os.path.abspath(args.manifest))
    _make_description_c_unity_safe(build_dir)
    if args.fwd_hdr:
        _generate_introspection_cpp_fwd(build_dir, args.fwd_hdr)

    _sync_stamp(args.stamp, input_files, build_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
