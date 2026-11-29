#!/usr/bin/env python3
"""Build Prium-Core Chromium 159 Win64 with dual-track GN flags, sccache, and pre-compile gates."""

from __future__ import annotations

import argparse
import ctypes
import logging
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
BUILD_TIMEOUT_EXIT_CODE = 124
STAGE_TIMEOUT_SECONDS = 3.5 * 60 * 60

logging.basicConfig(level=logging.INFO, format='[build_prium] %(levelname)s: %(message)s')
LOG = logging.getLogger('build_prium')

RESILIENT_NODE_PY = r"""#!/usr/bin/env python
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from os import path as os_path
import os
import platform
import shutil
import subprocess
import sys
import time


def GetBinaryPath():
  if platform.machine() == 'arm64':
    darwin_path = 'mac_arm64'
    darwin_name = 'node-darwin-arm64'
  else:
    darwin_path = 'mac'
    darwin_name = 'node-darwin-x64'
  return os_path.join(os_path.dirname(__file__), *{
    'Darwin': (darwin_path, darwin_name, 'bin', 'node'),
    'Linux': ('linux', 'node-linux-x64', 'bin', 'node'),
    'Windows': ('win', 'node.exe'),
  }[platform.system()])


def _RunWithCommand(cmd):
  process = subprocess.Popen(
      cmd, cwd=os.getcwd(), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
      universal_newlines=True, encoding='utf-8')
  stdout, stderr = process.communicate()
  return process.returncode, stdout, stderr


def RunNodeRaw(cmd_parts, stdout=None):
  return _RunWithCommand([GetBinaryPath()] + cmd_parts)


def RunNode(cmd_parts, stdout=None):
  bundled = GetBinaryPath()
  fallback = shutil.which('node') or bundled
  attempts = [
      (0, [bundled] + cmd_parts),
      (3, [bundled] + cmd_parts),
      (5, [bundled, '--liftoff-only'] + cmd_parts),
      (8, [fallback, '--liftoff-only'] + cmd_parts),
  ]
  last_cmd = attempts[0][1]
  code = 1
  out = ''
  err = ''
  for idx, (delay, cmd) in enumerate(attempts):
    if delay > 0:
      time.sleep(delay)
    last_cmd = cmd
    code, out, err = _RunWithCommand(cmd)
    if code == 0:
      return out
    sys.stderr.write(
        'node.py attempt %d/%d exited %d for %s\n'
        % (idx + 1, len(attempts), code, cmd[0]))

  errs = []
  if err:
    errs.append('stderr:\n' + err)
  if out:
    errs.append('stdout:\n' + out)
  errs.append('exit=%d' % code)
  raise RuntimeError('Command \'%s\' failed\n%s' % (
      ' '.join(last_cmd), '\n'.join(errs)))


if __name__ == '__main__':
  RunNode(sys.argv[1:])
"""


def _get_vcvars_path(arch: str = '64') -> Path:
    vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / (
        r'Microsoft Visual Studio\Installer\vswhere.exe'
    )
    res = subprocess.run(
        [str(vswhere), '-products', '*', '-prerelease', '-latest', '-property', 'installationPath'],
        check=True,
        stdout=subprocess.PIPE,
        text=True,
    )
    vcvars = Path(res.stdout.strip()) / 'VC' / 'Auxiliary' / 'Build' / f'vcvars{arch}.bat'
    if not vcvars.exists():
        raise RuntimeError(f'Missing vcvars batch script: {vcvars}')
    return vcvars


def _vc_env_setup_lines(cwd: Path) -> list[str]:
    lines = [
        f'call "{_get_vcvars_path()}" >nul',
        'set DEPOT_TOOLS_WIN_TOOLCHAIN=0',
        'set PYTHONUTF8=1',
    ]
    cpython_bin = cwd / 'third_party' / 'cpython3' / 'host' / 'bin'
    if (cpython_bin / 'python3.exe').exists():
        lines.append(f'set "PATH={cpython_bin};%PATH%"')
    return lines


def _run_vc_command(args: list[str], cwd: Path) -> None:
    cmd_input = [
        *_vc_env_setup_lines(cwd),
        ' '.join(f'"{a}"' for a in args),
        'exit',
        '',
    ]
    subprocess.run(
        ('cmd.exe', '/k'),
        input='\n'.join(cmd_input),
        cwd=cwd,
        check=True,
        encoding='utf-8',
    )


def _invoke_vc_process(args: list[str], cwd: Path, timeout_seconds: float) -> int:
    cmd_input = [
        *_vc_env_setup_lines(cwd),
        ' '.join(f'"{a}"' for a in args),
        'exit',
        '',
    ]
    with subprocess.Popen(
        ('cmd.exe', '/k'),
        cwd=cwd,
        encoding='utf-8',
        stdin=subprocess.PIPE,
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP,
    ) as proc:
        assert proc.stdin is not None
        proc.stdin.write('\n'.join(cmd_input))
        proc.stdin.close()
        try:
            proc.wait(timeout_seconds)
            return int(proc.returncode or 0)
        except subprocess.TimeoutExpired:
            for _ in range(3):
                ctypes.windll.kernel32.GenerateConsoleCtrlEvent(1, proc.pid)
                time.sleep(1)
            try:
                proc.wait(10)
            except Exception:
                proc.kill()
            raise KeyboardInterrupt


def _run_vc_command_timeout(args: list[str], cwd: Path, timeout_seconds: float) -> None:
    deadline = time.monotonic() + timeout_seconds
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise KeyboardInterrupt

    rc = _invoke_vc_process(args, cwd=cwd, timeout_seconds=remaining)
    if rc == 0:
        return

    # Surface every remaining compile error in one diagnostic -k 0 sweep
    # instead of failing at error #1 or blindly retrying deterministic bugs.
    sweep_budget = min(600.0, deadline - time.monotonic() - 60.0)
    if sweep_budget > 180.0 and '-k' not in args:
        sweep_args = list(args)
        sweep_args.insert(1, '0')
        sweep_args.insert(1, '-k')
        LOG.warning('Ninja exited %d; running bounded -k 0 diagnostic sweep (%.0fs)...', rc, sweep_budget)
        try:
            _invoke_vc_process(sweep_args, cwd=cwd, timeout_seconds=sweep_budget)
        except KeyboardInterrupt:
            LOG.warning('Diagnostic -k 0 sweep hit timeout budget cleanly.')
    raise RuntimeError(f'Ninja build failed with exit code {rc}')


def parse_gn_file(path: Path) -> dict[str, str]:
    """Parse key = value pairs from a GN args file, preserving last assignment."""
    entries: dict[str, str] = {}
    for raw_line in path.read_text(encoding='utf-8').splitlines():
        line = raw_line.split('#', 1)[0].strip()
        if not line:
            continue
        m = re.match(r'^([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.+)$', line)
        if not m:
            raise ValueError(f'Invalid GN assignment in {path}: {raw_line}')
        entries[m.group(1)] = m.group(2).strip()
    return entries


def build_merged_args(track: str, source_dir: Path) -> str:
    """Merge and deduplicate prium-base.gn + prium-<track>.gn + dynamic sccache/pgo args."""
    base_flags = parse_gn_file(ROOT_DIR / 'flags' / 'prium-base.gn')
    track_flags = parse_gn_file(ROOT_DIR / 'flags' / f'prium-{track}.gn')
    merged: dict[str, str] = {}
    merged.update(base_flags)
    merged.update(track_flags)

    if os.environ.get('SCCACHE_BUCKET', '').strip() and shutil.which('sccache'):
        merged['cc_wrapper'] = '"sccache"'

    if track == 'release':
        pgo_txt = source_dir / 'chrome' / 'build' / 'win64.pgo.txt'
        if pgo_txt.exists():
            prof_name = pgo_txt.read_text(encoding='utf-8').strip()
            prof_file = source_dir / 'chrome' / 'build' / 'pgo_profiles' / prof_name
            if prof_name and prof_file.exists():
                merged['pgo_data_path'] = f'"//chrome/build/pgo_profiles/{prof_name}"'
            else:
                raise RuntimeError(f'Missing release PGO profile: {prof_file}')

    lines = [f'{k} = {v}' for k, v in merged.items()]
    return '\n'.join(lines) + '\n'


def _install_resilient_node_wrapper(source_dir: Path) -> None:
    node_py = source_dir / 'third_party' / 'node' / 'node.py'
    if not node_py.parent.exists():
        return
    node_py.write_text(RESILIENT_NODE_PY, encoding='utf-8')
    LOG.info('Installed resilient node.py wrapper at %s', node_py)


def _collect_patch_surface_specs() -> tuple[list[str], list[tuple[str, str]]]:
    """Derive modified (.cc -> relpath) and paired-header specs from patches/series and chromium_src."""
    c_exts = {'.c', '.cc', '.cpp', '.mm'}
    source_paths: dict[str, None] = {}
    header_specs: dict[tuple[str, str], None] = {}

    series_path = ROOT_DIR / 'patches' / 'series'
    if series_path.exists():
        for raw in series_path.read_text(encoding='utf-8').splitlines():
            rel_patch = raw.split('#', 1)[0].strip()
            if not rel_patch:
                continue
            patch_file = series_path.parent / rel_patch
            if not patch_file.exists():
                continue
            for line in patch_file.read_text(encoding='utf-8').splitlines():
                if not line.startswith('+++ b/'):
                    continue
                rel = line[6:].strip()
                if rel == '/dev/null':
                    continue
                p = Path(rel)
                parent_obj = f'obj/{p.parent.as_posix()}/' if p.parent.as_posix() != '.' else 'obj/'
                if p.suffix in c_exts:
                    source_paths[p.as_posix()] = None
                elif p.suffix in {'.h', '.hpp'} and p.parts[0] not in {'build', 'chrome'} and p.parts[:2] != ('components', 'version_info'):
                    header_specs[(parent_obj, f'{p.stem}.obj')] = None

    chromium_src = ROOT_DIR / 'chromium_src'
    if chromium_src.exists():
        for p in sorted(chromium_src.rglob('*')):
            if not p.is_file():
                continue
            rel = p.relative_to(chromium_src)
            if rel.suffix in c_exts:
                source_paths[rel.as_posix()] = None

    return list(source_paths.keys()), list(header_specs.keys())


def _is_primary_non_test_obj(target: str) -> bool:
    return (
        target.startswith('obj/')
        and target.endswith('.obj')
        and '_for_' not in target
        and 'unittest' not in target
        and 'browsertest' not in target
        and '_perftest' not in target
    )


def _index_ninja_obj_sources(obj_root: Path, wanted_sources: set[str]) -> dict[str, list[str]]:
    """Map source paths (relative to source_dir) to generated primary .obj Ninja targets."""
    mapping: dict[str, list[str]] = {src: [] for src in wanted_sources}
    if not obj_root.exists() or not wanted_sources:
        return mapping
    for ninja_file in obj_root.rglob('*.ninja'):
        for line in ninja_file.read_text(encoding='utf-8', errors='replace').splitlines():
            if not line.startswith('build ') or '.obj:' not in line:
                continue
            lhs, rhs = line[6:].split(':', 1)
            lhs = lhs.strip().replace('\\', '/')
            if not _is_primary_non_test_obj(lhs):
                continue
            tokens = rhs.split()
            if len(tokens) < 2:
                continue
            src_tok = tokens[1].replace('\\', '/')
            if src_tok.startswith('../../'):
                src_rel = src_tok[6:]
                if src_rel in wanted_sources:
                    mapping[src_rel].append(lhs)
    return mapping


def _verify_build_graph_inputs(source_dir: Path, out_dir_rel: str) -> None:
    """Verify every leaf build input required by chrome exists on disk before compiling."""
    ninja_exe = source_dir / 'third_party' / 'ninja' / 'ninja.exe'
    out_dir_path = source_dir / out_dir_rel
    targets_res = subprocess.run(
        [str(ninja_exe), '-C', out_dir_rel, '-t', 'targets', 'all'],
        cwd=source_dir,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=True,
    )
    generated_targets = {
        line.rsplit(':', 1)[0].strip().replace('\\', '/').lstrip('./')
        for line in targets_res.stdout.splitlines()
        if line.strip()
    }
    inputs_res = subprocess.run(
        [str(ninja_exe), '-C', out_dir_rel, '-t', 'inputs', 'chrome'],
        cwd=source_dir,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=True,
    )
    missing: list[str] = []
    checked = 0
    for raw_line in inputs_res.stdout.splitlines():
        inp = raw_line.strip()
        if len(inp) >= 2 and inp[0] == '"' and inp[-1] == '"':
            inp = inp[1:-1]
        inp = inp.replace('\\', '/')
        if not inp:
            continue
        norm = inp.lstrip('./')
        if norm in generated_targets:
            continue
        checked += 1
        cand = Path(inp) if Path(inp).is_absolute() else (out_dir_path / inp)
        if not cand.exists():
            missing.append(inp)
    if missing:
        for sample in missing[:50]:
            LOG.error('Missing leaf build input: %s', sample)
        raise RuntimeError(
            f'Pre-compile build-graph input check failed: {len(missing)} missing leaf input(s) '
            f'(first={missing[0]})'
        )
    LOG.info('Verified %d leaf build inputs for target chrome (0 missing).', checked)


def _discover_gate_targets(source_dir: Path, out_dir_rel: str) -> tuple[list[str], list[str]]:
    source_paths, header_specs = _collect_patch_surface_specs()
    ninja_exe = source_dir / 'third_party' / 'ninja' / 'ninja.exe'
    res = subprocess.run(
        [str(ninja_exe), '-C', out_dir_rel, '-t', 'targets', 'all'],
        cwd=source_dir,
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
        check=False,
    )
    if res.returncode != 0:
        return [], []

    all_objs = {
        line.rsplit(':', 1)[0].strip().replace('\\', '/')
        for line in res.stdout.splitlines()
        if _is_primary_non_test_obj(line.rsplit(':', 1)[0].strip().replace('\\', '/'))
    }
    src_to_objs = _index_ninja_obj_sources((source_dir / out_dir_rel / 'obj'), set(source_paths))

    base_targets: list[str] = []
    patched_targets: list[str] = []
    unmatched_sources: list[str] = []
    for src in source_paths:
        matched_objs = [t for t in src_to_objs.get(src, []) if t in all_objs]
        if not matched_objs:
            unmatched_sources.append(src)
            continue
        for target in matched_objs:
            if target.startswith('obj/base/'):
                base_targets.append(target)
            else:
                patched_targets.append(target)

    for target in all_objs:
        filename = target.rsplit('/', 1)[-1]
        if any(target.startswith(prefix) and filename == obj_name for prefix, obj_name in header_specs):
            if target.startswith('obj/base/'):
                base_targets.append(target)
            else:
                patched_targets.append(target)

    if unmatched_sources:
        LOG.info('Patched sources without primary win64 target in ninja graph: %s', ', '.join(unmatched_sources))

    return sorted(set(base_targets)), sorted(set(patched_targets))


def _ensure_tmp_dirs() -> None:
    for var in ('TMP', 'TEMP'):
        val = os.environ.get(var)
        if val:
            Path(val).mkdir(parents=True, exist_ok=True)


def _resolve_gn_gen_extra_args(source_dir: Path) -> list[str]:
    """Return --script-executable fallback only if .gn points to a missing in-tree Python."""
    dotgn_path = source_dir / '.gn'
    if not dotgn_path.exists():
        return []
    dotgn_text = dotgn_path.read_text(encoding='utf-8', errors='replace')
    m = re.search(r'^\s*script_executable\s*=\s*"([^"]+)"', dotgn_text, re.M)
    if not m:
        return []
    script_exec = m.group(1)
    if not script_exec.startswith('//'):
        return []
    rel = script_exec.lstrip('/')
    candidates = (
        [source_dir / f'{rel}.exe', source_dir / f'{rel}.bat', source_dir / rel]
        if os.name == 'nt'
        else [source_dir / rel]
    )
    for cand in candidates:
        if cand.is_file():
            probe = subprocess.run([str(cand), '--version'], capture_output=True, text=True, check=False)
            if probe.returncode == 0:
                return []
    LOG.warning('Configured .gn script_executable %s missing; falling back to %s', script_exec, sys.executable)
    return [f'--script-executable={sys.executable}']


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--track', choices=('dev', 'release'), default='release')
    parser.add_argument('--ci', action='store_true')
    parser.add_argument('-j', '--thread-count', type=int, default=None)
    parser.add_argument('--source-dir', type=Path, default=ROOT_DIR / 'build' / 'src')
    parser.add_argument('--out-dir', default=r'out\Default')
    args = parser.parse_args()

    source_dir: Path = args.source_dir.resolve()
    out_dir_path = source_dir / args.out_dir
    _ensure_tmp_dirs()

    if not args.ci or not (out_dir_path / 'args.gn').exists():
        out_dir_path.mkdir(parents=True, exist_ok=True)
        args_gn_content = build_merged_args(args.track, source_dir)
        (out_dir_path / 'args.gn').write_text(args_gn_content, encoding='utf-8')
        LOG.info('Wrote deduplicated args.gn for track=%s', args.track)

    _install_resilient_node_wrapper(source_dir)

    gn_exe = out_dir_path / 'gn.exe'
    if not args.ci or not gn_exe.exists():
        _run_vc_command(
            [sys.executable, r'tools\gn\bootstrap\bootstrap.py', '-o', f'{args.out_dir}\\gn.exe', '--skip-generate-buildfiles'],
            cwd=source_dir,
        )
        _run_vc_command(
            [
                f'{args.out_dir}\\gn.exe',
                'gen',
                args.out_dir,
                '--fail-on-unused-args',
                *_resolve_gn_gen_extra_args(source_dir),
            ],
            cwd=source_dir,
        )

    buildtools_gn = source_dir / 'buildtools' / 'win' / 'gn.exe'
    if gn_exe.exists() and not buildtools_gn.exists():
        buildtools_gn.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(gn_exe, buildtools_gn)

    _verify_build_graph_inputs(source_dir, args.out_dir)

    bindgen_exe = source_dir / 'third_party' / 'rust-toolchain' / 'bin' / 'bindgen.exe'
    if not bindgen_exe.exists():
        _run_vc_command([sys.executable, r'tools\rust\build_bindgen.py', '--skip-test'], cwd=source_dir)

    base_objs, patched_objs = _discover_gate_targets(source_dir, args.out_dir)
    if base_objs:
        LOG.info('Pre-compile gate (base): %d targets with ninja -k 0', len(base_objs))
        _run_vc_command([r'third_party\ninja\ninja.exe', '-k', '0', '-j', '4', '-C', args.out_dir, *base_objs], cwd=source_dir)
    _run_vc_command(
        [
            r'third_party\ninja\ninja.exe',
            '-j',
            '2',
            '-C',
            args.out_dir,
            'gen/third_party/devtools-frontend/src/front_end/entrypoints/main/main-meta.js',
        ],
        cwd=source_dir,
    )
    if patched_objs:
        LOG.info('Pre-compile gate (patched surface): %d targets with ninja -k 0', len(patched_objs))
        _run_vc_command([r'third_party\ninja\ninja.exe', '-k', '0', '-j', '4', '-C', args.out_dir, *patched_objs], cwd=source_dir)

    ninja_cmd = [r'third_party\ninja\ninja.exe']
    if args.thread_count is not None:
        ninja_cmd.extend(['-j', str(args.thread_count)])
    ninja_cmd.extend(['-C', args.out_dir, 'chrome'])

    if args.ci:
        try:
            _run_vc_command_timeout(ninja_cmd, cwd=source_dir, timeout_seconds=STAGE_TIMEOUT_SECONDS)
        except KeyboardInterrupt:
            LOG.warning('Build stage hit 3.5h timeout; exiting with %d for stage resume.', BUILD_TIMEOUT_EXIT_CODE)
            return BUILD_TIMEOUT_EXIT_CODE
        subprocess.run(
            [sys.executable, str(ROOT_DIR / 'scripts' / 'package_prium.py'), '--source-dir', str(source_dir), '--out-dir', args.out_dir],
            check=True,
        )
    else:
        _run_vc_command(ninja_cmd, cwd=source_dir)

    return 0


if __name__ == '__main__':
    sys.exit(main())
