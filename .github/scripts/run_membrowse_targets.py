#!/usr/bin/env python3
"""Build and upload all configured targets for one MCU in a CI job."""

import argparse
import json
import os
import shlex
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

from generate_membrowse_targets import CORE_INSTALL_CMD, CONFIG_PATH, ROOT, generate_targets


def run(command: list[str] | str, *, shell: bool = False) -> int:
    result = subprocess.run(command, cwd=ROOT, shell=shell, check=False)
    return result.returncode


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--mcu", required=True, help="Configured MCU name to process")
    args = parser.parse_args()

    api_key = os.environ.get("MEMBROWSE_API_KEY", "")
    config = json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
    targets = [
        target
        for target in generate_targets(config)
        if target["target_name"].startswith(f"{args.mcu}/")
    ]
    if not targets:
        print(f"No MemBrowse targets found for MCU '{args.mcu}'.", file=sys.stderr)
        return 1
    failures = []

    print("Installing Arduino CLI and the CH32 core...", flush=True)
    if run(config["setup_cmd"], shell=True) != 0:
        return 1

    print("Replacing the installed core with this checkout...", flush=True)
    if run(CORE_INSTALL_CMD, shell=True) != 0:
        return 1

    print("Installing MemBrowse CLI...", flush=True)
    if run([sys.executable, "-m", "pip", "install", "membrowse"]) != 0:
        return 1

    # Build the first target alone so a core shared by the targets is compiled
    # and cached once, then build the rest in parallel. Reports are uploaded
    # one at a time in the original order as their builds finish.
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 1) as pool:
        builds = [pool.submit(build, targets[0])]
        builds[0].result()
        builds.extend(pool.submit(build, target) for target in targets[1:])
        upload_reports(targets, builds, api_key, failures)

    if failures:
        print("\nSome MemBrowse targets failed:", file=sys.stderr)
        for target_name, reason in failures:
            print(f"- {target_name}: {reason}", file=sys.stderr)
        return 1

    print(f"\nSuccessfully built and uploaded {len(targets)} targets for {args.mcu}.")
    return 0


def build(target: dict) -> subprocess.CompletedProcess:
    """Compile one target, capturing its output so parallel logs stay readable."""
    compile_command = target["build_cmd"].split(" && arduino-cli compile ", 1)[1]
    # The bundled ctags can pick the same temporary file name in parallel
    # builds, so each build gets its own temporary directory.
    with tempfile.TemporaryDirectory(prefix="membrowse-build-") as build_temp:
        env = {**os.environ, "TMP": build_temp, "TEMP": build_temp, "TMPDIR": build_temp}
        return subprocess.run(
            f"arduino-cli compile {compile_command}", cwd=ROOT, shell=True, env=env,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False,
        )


def upload_reports(targets: list[dict], builds: list, api_key: str, failures: list) -> None:
    for index, (target, future) in enumerate(zip(targets, builds), start=1):
        result = future.result()
        print(f"\n[{index}/{len(targets)}] {target['target_name']}: built", flush=True)
        print(result.stdout, end="", flush=True)
        if result.returncode != 0:
            failures.append((target["target_name"], "build failed"))
            continue

        report_command = [
            "membrowse",
            "-v",
            "INFO",
            "report",
            target["elf"],
            target["ld"],
            "--map-file",
            target["map_file"],
            # Fork PRs have no repository secrets. In GitHub mode, MemBrowse
            # supports tokenless uploads for projects marked as open source.
            "--upload",
            "--github",
            "--target-name",
            target["target_name"],
        ]

        if api_key:
            report_command.extend(["--api-key", api_key])
        api_url = os.environ.get("MEMBROWSE_API_URL", "").strip()
        if api_url:
            report_command.extend(["--api-url", api_url])

        for definition in shlex.split(target["linker_vars"]):
            report_command.extend(["--def", definition])

        action = "uploading report" if api_key else "uploading report (tokenless)"
        print(f"[{index}/{len(targets)}] {target['target_name']}: {action}", flush=True)
        if run(report_command) != 0:
            failures.append((target["target_name"], "MemBrowse analysis/upload failed"))


if __name__ == "__main__":
    raise SystemExit(main())
