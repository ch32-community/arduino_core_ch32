#!/usr/bin/env python3
"""Add a dev build of the core to the beta Boards Manager index.

Run by .github/workflows/dev_build.yml for each pull request merged into main.
It adds a new platform entry to the index, keeps the --keep most recently
merged dev builds, leaves tagged release entries alone, and prints the archive
names of the removed dev builds (one per line) so the workflow can delete
their release assets.

Dev builds are pruned in the order they were added (merge order), not by PR
number: PRs are numbered when opened, so they are not merged in number order.

Tool dependencies come from the newest platform entry already in the index.
Tools that platform.txt pins by version ({runtime.tools.NAME-VERSION.path})
use the pinned version instead, so a compiler update on main is carried
over without editing the index by hand.
"""

import argparse
import json
import re
import sys
from pathlib import Path

# YYMMDD-dev-build.PR.N. "PR.N", not "PR-N": a dot makes N a numeric semver
# identifier, so PR.99 sorts below PR.214 (as text, "PR-99" sorts above "PR-214").
# A manual build of a commit that is not a PR merge adds the commits since the
# last merged PR: PR.194.2 sorts after PR.194 and before PR.195.
DEV_VERSION = re.compile(r'^\d{6}-dev-build\.PR\.\d+(\.\d+)?$')
# The name ends at the first "-<digit>": riscv-gcc-15.0.0 -> (riscv-gcc, 15.0.0)
PINNED_TOOL = re.compile(r'\{runtime\.tools\.([A-Za-z0-9_.-]+?)-(\d[^{}]*)\.path\}')


def pinned_tools(platform_txt):
    """Tool versions platform.txt refers to explicitly, as {name: version}."""
    pins = {}
    for name, version in PINNED_TOOL.findall(platform_txt.read_text(encoding='utf-8')):
        if pins.get(name, version) != version:
            sys.exit(f'platform.txt pins {name} to both {pins[name]} and {version}')
        pins[name] = version
    return pins


def board_names(boards_txt):
    """Display names of the boards in boards.txt, in file order."""
    names = []
    for line in boards_txt.read_text(encoding='utf-8').splitlines():
        match = re.match(r'^([^.#\s]+)\.name=(.+)$', line.strip())
        if match and match.group(2) not in names:
            names.append(match.group(2))
    return [{'name': name} for name in names]


def is_dev_build(version):
    return DEV_VERSION.match(version) is not None


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--index', type=Path, required=True, help='package index JSON to update in place')
    parser.add_argument('--version', required=True, help='e.g. 261215-dev-build.PR.214 or 261215-dev-build.PR.214.2')
    parser.add_argument('--archive', type=Path, required=True, help='the built core zip')
    parser.add_argument('--url', required=True, help='download URL of the zip')
    parser.add_argument('--sha256', required=True)
    parser.add_argument('--platform-txt', type=Path, required=True)
    parser.add_argument('--boards-txt', type=Path, required=True)
    parser.add_argument('--keep', type=int, default=10, help='dev builds to keep (default 10)')
    args = parser.parse_args()

    if not is_dev_build(args.version):
        sys.exit(f'{args.version!r} is not a dev build version (YYMMDD-dev-build.PR.N or YYMMDD-dev-build.PR.N.M)')

    index = json.loads(args.index.read_text(encoding='utf-8'))
    if len(index['packages']) != 1:
        sys.exit('expected exactly one package in the index')
    package = index['packages'][0]
    platforms = package['platforms']
    if not platforms:
        sys.exit('the index has no platform entry to copy settings from')
    template = platforms[-1]

    # Tool dependencies: the newest entry's, with platform.txt's pinned versions.
    pins = pinned_tools(args.platform_txt)
    deps = []
    for dep in template['toolsDependencies']:
        deps.append(dict(dep, version=pins.pop(dep['name'], dep['version'])))
    for name, version in pins.items():  # pinned in platform.txt but new to the index
        deps.append({'packager': package['name'], 'name': name, 'version': version})
    available = {(t['name'], t['version']) for t in package.get('tools', [])}
    missing = [f"{d['name']}@{d['version']}" for d in deps
               if d['packager'] == package['name'] and (d['name'], d['version']) not in available]
    if missing:
        sys.exit('These tools are not in the index; add them to its "tools" list first: '
                 + ', '.join(missing))

    entry = {
        'name': template['name'],
        'architecture': template['architecture'],
        'version': args.version,
        'category': template.get('category', 'Contributed'),
        'help': template.get('help', package.get('help', {})),
        'url': args.url,
        'archiveFileName': args.archive.name,
        'checksum': f'SHA-256:{args.sha256}',
        'size': str(args.archive.stat().st_size),
        'boards': board_names(args.boards_txt),
        'toolsDependencies': deps,
    }

    # Dev builds stay in the order they were added, newest last. Re-running a
    # build moves it to the end. Keep the --keep most recently added.
    others = [p for p in platforms if p['version'] != args.version]
    dev = [p for p in others if is_dev_build(p['version'])] + [entry]
    kept, removed = dev[-args.keep:], dev[:-args.keep]
    releases = [p for p in others if not is_dev_build(p['version'])]
    package['platforms'] = releases + kept

    args.index.write_text(json.dumps(index, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    for platform in removed:
        print(platform['archiveFileName'])


if __name__ == '__main__':
    main()
