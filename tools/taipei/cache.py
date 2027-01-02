"""Mtime- and size-fingerprinted atomic pickle cache for Taipei City open-data build stages.

Why: Eliminates re-parsing 1.16M doorplate CSV rows (~14.5 s) and 12-district OSM JSONs (~40–60 s)
     on every build_city.py iteration while auto-invalidating whenever source data OR parser code changes.
Depends on: Python stdlib only (hashlib, os, pathlib, pickle, tempfile).
Used by: tools/taipei/build_city.py.
"""

from __future__ import annotations

import hashlib
import os
import pathlib
import pickle
import tempfile
import time
from typing import Any, Callable


def default_cache_dir(fallback_dir: pathlib.Path | None = None) -> pathlib.Path:
    env = os.environ.get("TAIPEI_CACHE_DIR")
    if env:
        return pathlib.Path(env)
    tmp_dir = pathlib.Path("/tmp/rt-taipei-cache")
    if pathlib.Path("/tmp").exists():
        return tmp_dir
    if fallback_dir is not None:
        return fallback_dir / ".cache"
    return pathlib.Path("build/taipei/.cache")


def _compute_fingerprint(dep_paths: list[pathlib.Path], extra_key: str, version: int) -> str:
    h = hashlib.sha256()
    h.update(f"v={version}|k={extra_key}\n".encode("utf-8"))
    for p in sorted(dep_paths, key=lambda x: str(x)):
        try:
            st = p.stat()
            h.update(f"{p.resolve()}|{st.st_size}|{st.st_mtime_ns}\n".encode("utf-8"))
        except OSError:
            h.update(f"{p}|MISSING\n".encode("utf-8"))
    return h.hexdigest()


def load_or_build_cache(
    name: str,
    dep_paths: list[pathlib.Path],
    builder_fn: Callable[[], Any],
    *,
    extra_key: str = "",
    version: int = 1,
    cache_dir: pathlib.Path | None = None,
    verbose: bool = True,
) -> Any:
    """Return cached payload if fingerprint matches, else rebuild via builder_fn and save atomically."""
    if os.environ.get("TAIPEI_NO_CACHE") == "1":
        return builder_fn()

    cdir = cache_dir if cache_dir is not None else default_cache_dir()
    cpath = cdir / f"{name}.pkl"
    fp = _compute_fingerprint(dep_paths, extra_key, version)

    if cpath.exists():
        t0 = time.monotonic()
        try:
            with cpath.open("rb") as f:
                stored_fp, payload = pickle.load(f)
            if stored_fp == fp:
                if verbose:
                    print(f"[cache] HIT  {name} ({time.monotonic() - t0:.2f}s)", flush=True)
                return payload
        except Exception:
            pass

    t0 = time.monotonic()
    payload = builder_fn()
    dt = time.monotonic() - t0
    try:
        cdir.mkdir(parents=True, exist_ok=True)
        fd, tmp_name = tempfile.mkstemp(prefix=f"{name}_", suffix=".tmp", dir=str(cdir))
        try:
            with os.fdopen(fd, "wb") as f:
                pickle.dump((fp, payload), f, protocol=pickle.HIGHEST_PROTOCOL)
            os.replace(tmp_name, cpath)
        except Exception:
            try:
                os.unlink(tmp_name)
            except OSError:
                pass
            raise
        if verbose:
            print(f"[cache] SAVE {name} (built in {dt:.2f}s -> {cpath})", flush=True)
    except Exception as exc:
        if verbose:
            print(f"[cache] WARN could not persist {name}: {exc}", flush=True)
    return payload
