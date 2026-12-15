#!/usr/bin/env python3
"""Minimal stdlib replacement for `setup.py egg_info` on ROSIDL Python packages."""

from __future__ import annotations

import argparse
import importlib.util
import os
import py_compile
import re


def _write_if_changed(path: str, content: str) -> None:
    if os.path.exists(path):
        try:
            with open(path, "r", encoding="utf-8") as fh:
                if fh.read() == content:
                    return
        except OSError:
            pass
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(content)


def _compile_py_tree(py_src_dir: str, install_py_dir: str = "", py_files_only: list[str] | None = None) -> None:
    """Compile generated Python files into local __pycache__ for zero-python install."""
    if not os.path.isdir(py_src_dir):
        return
    py_src_dir = os.path.abspath(py_src_dir)
    install_py_dir = install_py_dir.rstrip("/") if install_py_dir else ""

    if py_files_only:
        candidates = [os.path.join(py_src_dir, fn) for fn in py_files_only]
        for src_py in candidates:
            if not os.path.isfile(src_py):
                continue
            rel = os.path.relpath(src_py, py_src_dir).replace(os.sep, "/")
            cfile = importlib.util.cache_from_source(src_py)
            os.makedirs(os.path.dirname(cfile), exist_ok=True)
            dfile = f"{install_py_dir}/{rel}" if install_py_dir else src_py
            py_compile.compile(src_py, cfile=cfile, dfile=dfile, doraise=True)
        return

    for root, dirs, files in os.walk(py_src_dir):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        py_set = {fn for fn in files if fn.endswith(".py")}
        pycache_dir = os.path.join(root, "__pycache__")
        if os.path.isdir(pycache_dir):
            # Remove orphaned .pyc files if an interface (.msg/.srv) was deleted.
            expected_pyc = {
                os.path.basename(importlib.util.cache_from_source(os.path.join(root, fn)))
                for fn in py_set
            }
            for cached in os.listdir(pycache_dir):
                if cached.endswith(".pyc") and cached not in expected_pyc:
                    try:
                        os.remove(os.path.join(pycache_dir, cached))
                    except OSError:
                        pass
        for fn in sorted(py_set):
            src_py = os.path.join(root, fn)
            rel = os.path.relpath(src_py, py_src_dir).replace(os.sep, "/")
            cfile = importlib.util.cache_from_source(src_py)
            os.makedirs(os.path.dirname(cfile), exist_ok=True)
            dfile = f"{install_py_dir}/{rel}" if install_py_dir else src_py
            py_compile.compile(src_py, cfile=cfile, dfile=dfile, doraise=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src-dir", default="")
    ap.add_argument("--pkg", default="")
    ap.add_argument("--py-src-dir", default="")
    ap.add_argument("--install-py-dir", default="")
    ap.add_argument("--only-pyc", action="store_true")
    ap.add_argument("--pyc-file", action="append", default=[])
    args = ap.parse_args()

    if not args.only_pyc:
        if not args.src_dir or not args.pkg:
            ap.error("--src-dir and --pkg are required unless --only-pyc is specified")
        src_dir = os.path.abspath(args.src_dir)
        pkg = args.pkg
        version = "0.0.0"

        setup_py = os.path.join(src_dir, "setup.py")
        if os.path.exists(setup_py):
            setup_txt = open(setup_py, "r", encoding="utf-8").read()
            m_name = re.search(r"name\s*=\s*['\"]([^'\"]+)['\"]", setup_txt)
            m_ver = re.search(r"version\s*=\s*['\"]([^'\"]+)['\"]", setup_txt)
            if m_name:
                pkg = m_name.group(1)
            if m_ver:
                version = m_ver.group(1)

        egg_dir = os.path.join(src_dir, f"{pkg}.egg-info")
        os.makedirs(egg_dir, exist_ok=True)

        pkg_info = f"Metadata-Version: 2.1\nName: {pkg}\nVersion: {version}\n"
        top_level = f"{pkg}\n"
        dep_links = "\n"

        sources: list[str] = []
        if os.path.exists(setup_py):
            sources.append("setup.py")
        init_py = os.path.join(src_dir, pkg, "__init__.py")
        if os.path.exists(init_py):
            sources.append(f"{pkg}/__init__.py")

        sources.extend([
            f"{pkg}.egg-info/PKG-INFO",
            f"{pkg}.egg-info/SOURCES.txt",
            f"{pkg}.egg-info/dependency_links.txt",
            f"{pkg}.egg-info/top_level.txt",
        ])

        extra_py: list[str] = []
        pkg_dir = os.path.join(src_dir, pkg)
        if os.path.isdir(pkg_dir):
            for root, dirs, files in os.walk(pkg_dir):
                dirs[:] = sorted(d for d in dirs if d != "__pycache__")
                for fn in sorted(files):
                    if not fn.endswith(".py"):
                        continue
                    rel = os.path.relpath(os.path.join(root, fn), src_dir).replace(os.sep, "/")
                    if rel != f"{pkg}/__init__.py":
                        extra_py.append(rel)
        sources.extend(sorted(extra_py))

        _write_if_changed(os.path.join(egg_dir, "PKG-INFO"), pkg_info)
        _write_if_changed(os.path.join(egg_dir, "dependency_links.txt"), dep_links)
        _write_if_changed(os.path.join(egg_dir, "top_level.txt"), top_level)
        _write_if_changed(os.path.join(egg_dir, "SOURCES.txt"), "\n".join(sources))

    if args.py_src_dir:
        _compile_py_tree(
            args.py_src_dir,
            args.install_py_dir,
            py_files_only=args.pyc_file if args.pyc_file else None,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
