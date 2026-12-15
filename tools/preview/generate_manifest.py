#!/usr/bin/env python3
"""Index public Bedrock sample assets without redistributing them."""
import argparse
import json
import pathlib
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--repo', required=True)
    parser.add_argument('--out', required=True)
    args = parser.parse_args()
    git = ['git', '-C', args.repo]
    ref = subprocess.check_output(git + ['rev-parse', 'HEAD'], text=True).strip()
    paths = subprocess.check_output(git + ['ls-tree', '-r', '--name-only', 'HEAD', 'resource_pack'], text=True).splitlines()
    files = []
    for path in paths:
        relative = path.removeprefix('resource_pack/')
        if relative.startswith(('ui/', 'font/', 'fonts/', 'textures/')) or relative.startswith(('texts/en_US/font/', 'texts/en_GB/font/', 'texts/en_US/fonts/', 'texts/en_GB/fonts/')) or relative in ('texts/en_US.lang', 'texts/en_GB.lang', 'texts/languages.json'):
            files.append(relative)
    if not any(p.startswith('ui/') for p in files):
        raise SystemExit('No UI files found in Bedrock sample index')
    out = pathlib.Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps({'repository': 'Mojang/bedrock-samples', 'ref': ref, 'files': files}, separators=(',', ':')))
    print(f'Indexed {len(files)} public UI, font, texture and text assets at {ref}')


if __name__ == '__main__':
    main()
