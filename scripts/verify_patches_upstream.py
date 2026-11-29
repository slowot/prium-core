#!/usr/bin/env python3
"""Verify every patch in patches/series applies cleanly against exact upstream Chromium sources."""

from __future__ import annotations

import argparse
import base64
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
CACHE_ROOT = ROOT_DIR / '.cache' / 'upstream'


def read_series(series_path: Path) -> list[Path]:
    patches: list[Path] = []
    for raw in series_path.read_text(encoding='utf-8').splitlines():
        line = raw.split('#', 1)[0].strip()
        if line:
            patches.append(series_path.parent / line)
    return patches


def extract_patch_targets(patch_paths: list[Path]) -> list[str]:
    targets: list[str] = []
    seen: set[str] = set()
    for p in patch_paths:
        for line in p.read_text(encoding='utf-8').splitlines():
            if line.startswith('+++ b/'):
                rel = line[6:].strip()
                if rel != '/dev/null' and rel not in seen:
                    seen.add(rel)
                    targets.append(rel)
    return targets


def _urlopen_text(url: str, timeout: int = 20) -> str:
    last_err: Exception | None = None
    for attempt in range(5):
        try:
            req = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
            return base64.b64decode(urllib.request.urlopen(req, timeout=timeout).read()).decode('utf-8', errors='replace')
        except urllib.error.HTTPError as exc:
            last_err = exc
            if exc.code == 404:
                raise
            if exc.code in (429, 500, 502, 503, 504) and attempt < 4:
                time.sleep(1.5 * (attempt + 1))
                continue
            raise
        except (TimeoutError, urllib.error.URLError) as exc:
            last_err = exc
            if attempt < 4:
                time.sleep(1.5 * (attempt + 1))
                continue
            raise
    assert last_err is not None
    raise last_err


def _resolve_deps_revisions(version: str, cache_dir: Path, refresh: bool = False) -> tuple[str, str, str]:
    cached_deps = cache_dir / 'DEPS'
    if cached_deps.exists() and not refresh:
        deps = cached_deps.read_text(encoding='utf-8', errors='replace')
    else:
        url = f'https://chromium.googlesource.com/chromium/src/+/refs/tags/{version}/DEPS?format=TEXT'
        deps = _urlopen_text(url, timeout=20)
        cached_deps.parent.mkdir(parents=True, exist_ok=True)
        cached_deps.write_text(deps, encoding='utf-8')
    gn_m = re.search(r"'gn_version':\s*'git_revision:([0-9a-f]{40})'", deps)
    dt_m = re.search(r"'devtools_frontend_revision':\s*'([0-9a-f]{40})'", deps)
    dawn_m = re.search(r"'dawn_revision':\s*'([0-9a-f]{40})'", deps)
    return (
        gn_m.group(1) if gn_m else 'main',
        dt_m.group(1) if dt_m else 'main',
        dawn_m.group(1) if dawn_m else 'main',
    )


def _candidate_urls(version: str, gn_rev: str, dt_rev: str, dawn_rev: str, rel_path: str) -> list[str]:
    urls = [f'https://chromium.googlesource.com/chromium/src/+/refs/tags/{version}/{rel_path}?format=TEXT']
    if rel_path.startswith('tools/gn/'):
        sub = rel_path.removeprefix('tools/gn/')
        urls.append(f'https://gn.googlesource.com/gn/+/{gn_rev}/{sub}?format=TEXT')
    elif rel_path.startswith('third_party/devtools-frontend/src/'):
        sub = rel_path.removeprefix('third_party/devtools-frontend/src/')
        urls.append(f'https://chromium.googlesource.com/devtools/devtools-frontend/+/{dt_rev}/{sub}?format=TEXT')
    elif rel_path.startswith('third_party/dawn/'):
        sub = rel_path.removeprefix('third_party/dawn/')
        urls.append(f'https://dawn.googlesource.com/dawn/+/{dawn_rev}/{sub}?format=TEXT')
    return urls


def _fetch_one(version: str, gn_rev: str, dt_rev: str, dawn_rev: str, rel_path: str, cache_dir: Path, refresh: bool) -> str:
    dest = cache_dir / rel_path
    if dest.exists() and not refresh:
        return rel_path
    last_err: Exception | None = None
    for url in _candidate_urls(version, gn_rev, dt_rev, dawn_rev, rel_path):
        try:
            text = _urlopen_text(url, timeout=20)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(text.encode('utf-8'))
            return rel_path
        except urllib.error.HTTPError as exc:
            last_err = exc
            if exc.code == 404:
                continue
            raise
    raise RuntimeError(f'Failed to fetch {rel_path}@{version}: {last_err}')


def fetch_upstream_targets(version: str, rel_paths: list[str], refresh: bool = False) -> Path:
    cache_dir = CACHE_ROOT / version
    gn_rev, dt_rev, dawn_rev = _resolve_deps_revisions(version, cache_dir, refresh=refresh)
    with ThreadPoolExecutor(max_workers=4) as pool:
        futs = {pool.submit(_fetch_one, version, gn_rev, dt_rev, dawn_rev, rel, cache_dir, refresh): rel for rel in rel_paths}
        for fut in as_completed(futs):
            fut.result()
    return cache_dir


def verify_patches_apply_cleanly(version: str, series_path: Path, refresh: bool = False) -> list[tuple[str, int]]:
    patches = read_series(series_path)
    targets = extract_patch_targets(patches)
    cache_dir = fetch_upstream_targets(version, targets, refresh=refresh)

    tmp = Path(tempfile.mkdtemp(prefix='prium_upstream_verify_'))
    results: list[tuple[str, int]] = []
    try:
        for rel in targets:
            src = cache_dir / rel
            dst = tmp / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)

        subprocess.run(['git', 'init', '-q'], cwd=tmp, check=True)
        subprocess.run(['git', 'config', 'core.autocrlf', 'false'], cwd=tmp, check=True)
        subprocess.run(['git', 'config', 'core.hooksPath', os.devnull], cwd=tmp, check=True)
        subprocess.run(['git', 'config', 'user.email', 'verify@prium-core.invalid'], cwd=tmp, check=True)
        subprocess.run(['git', 'config', 'user.name', 'Prium Verifier'], cwd=tmp, check=True)
        subprocess.run(['git', 'add', '-A'], cwd=tmp, check=True)
        subprocess.run(['git', 'commit', '--no-verify', '-q', '-m', f'upstream {version}'], cwd=tmp, check=True)

        for patch in patches:
            rel_patch = patch.relative_to(ROOT_DIR)
            res = subprocess.run(
                ['git', 'apply', '--verbose', str(patch)],
                cwd=tmp,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding='utf-8',
                errors='replace',
            )
            if res.returncode != 0:
                raise RuntimeError(f'Patch {rel_patch} failed to apply cleanly against {version}:\n{res.stdout}')
            fuzz_lines = [l for l in res.stdout.splitlines() if 'fuzz' in l.lower()]
            if fuzz_lines:
                raise RuntimeError(f'Patch {rel_patch} applied with fuzz:\n' + '\n'.join(fuzz_lines))
            file_count = sum(1 for l in patch.read_text(encoding='utf-8').splitlines() if l.startswith('+++ b/'))
            results.append((rel_patch.as_posix(), file_count))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return results


def verify_upstream_toolchain_contract(version: str, cache_dir: Path, refresh: bool = False) -> None:
    """Verify upstream DEPS cpython3_version and .gn script_executable match UPSTREAM.lock.json."""
    lock = json.loads((ROOT_DIR / 'UPSTREAM.lock.json').read_text(encoding='utf-8'))
    assert lock['version'] == version, f"UPSTREAM.lock.json version {lock['version']} != {version}"

    gn_rev, dt_rev, dawn_rev = _resolve_deps_revisions(version, cache_dir, refresh=refresh)
    deps_text = (cache_dir / 'DEPS').read_text(encoding='utf-8', errors='replace')
    m_py = re.search(r"'cpython3_version'\s*:\s*'version:([^']+)'", deps_text)
    if not m_py or m_py.group(1) != lock['cpython3_version']:
        raise RuntimeError(
            f"DEPS cpython3_version mismatch: upstream={m_py.group(1) if m_py else None} "
            f"vs lock={lock.get('cpython3_version')}"
        )

    _fetch_one(version, gn_rev, dt_rev, dawn_rev, 'third_party/dawn/DEPS', cache_dir, refresh)
    dawn_deps_text = (cache_dir / 'third_party' / 'dawn' / 'DEPS').read_text(encoding='utf-8', errors='replace')
    m_go = re.search(r"'dawn_go_version'\s*:\s*'version:([^']+)'", dawn_deps_text)
    locked_go = lock['toolchains'].get('dawn-go', {}).get('version')
    if not m_go or m_go.group(1) != locked_go:
        raise RuntimeError(
            f"dawn DEPS dawn_go_version mismatch: upstream={m_go.group(1) if m_go else None} "
            f"vs lock={locked_go}"
        )

    _fetch_one(version, 'main', 'main', 'main', '.gn', cache_dir, refresh)
    dotgn_text = (cache_dir / '.gn').read_text(encoding='utf-8', errors='replace')
    m_exec = re.search(r'^\s*script_executable\s*=\s*"([^"]+)"', dotgn_text, re.M)
    if m_exec and m_exec.group(1).startswith('//'):
        rel_exec = m_exec.group(1).lstrip('/')
        covered = any(
            rel_exec.startswith(spec['output_path'].rstrip('/') + '/')
            for spec in lock['toolchains'].values()
        )
        if not covered:
            raise RuntimeError(
                f"Upstream .gn script_executable={m_exec.group(1)!r} is not covered by any UPSTREAM.lock.json toolchain"
            )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--version', default=(ROOT_DIR / 'VERSION').read_text(encoding='utf-8').strip())
    parser.add_argument('--series', type=Path, default=ROOT_DIR / 'patches' / 'series')
    parser.add_argument('--refresh', action='store_true')
    args = parser.parse_args()

    results = verify_patches_apply_cleanly(args.version, args.series, refresh=args.refresh)
    verify_upstream_toolchain_contract(args.version, CACHE_ROOT / args.version, refresh=args.refresh)
    total_files = sum(count for _, count in results)
    print(
        f'verify_patches_upstream.py: ALL {len(results)} patches / {total_files} file hunks '
        f'and .gn/DEPS toolchain contract verified CLEAN against {args.version}'
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
