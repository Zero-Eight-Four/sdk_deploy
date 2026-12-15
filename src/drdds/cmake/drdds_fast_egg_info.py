#!/usr/bin/env python3
"""Minimal stdlib replacement for `setup.py egg_info` on ROSIDL Python packages."""

from __future__ import annotations

import argparse
import os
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


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src-dir", required=True)
    ap.add_argument("--pkg", required=True)
    args = ap.parse_args()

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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
