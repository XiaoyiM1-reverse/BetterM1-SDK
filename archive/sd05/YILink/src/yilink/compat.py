"""Offline, exact-byte match. Does not authenticate a connected device."""
import hashlib
import json
from importlib.resources import files
from pathlib import Path
from . import __version__


def lock():
    data = json.loads(files('yilink').joinpath('rc1.json').read_bytes())
    if data['yilink_version'] != '0.1.0' or data['protocol'] != 1:
        raise ValueError('软件包与协议清单不一致')
    return data


def pins():
    preview = json.loads(files('yilink').joinpath('preview.json').read_bytes())
    debug = json.loads(files('yilink').joinpath('debug02.json').read_bytes())
    single = json.loads(files('yilink').joinpath('single03.json').read_bytes())
    resident = json.loads(files('yilink').joinpath('resident04.json').read_bytes())
    sd05=json.loads(files('yilink').joinpath('sd05.json').read_bytes())
    if sd05['yilink_version'] != __version__ or resident['yilink_version'] != '0.2.0a4' or single['yilink_version'] != '0.2.0a3' or debug['yilink_version'] != '0.2.0a2' or preview['yilink_version'] != '0.2.0a1':
        raise ValueError('预览版清单不匹配')
    return lock(), preview, debug, single, resident, sd05


def verify_loader(path):
    entries = pins()
    with Path(path).open('rb') as stream:
        blob = stream.read(max(p['size'] for p in entries) + 1)
    digest = hashlib.sha256(blob).hexdigest()
    for pin in entries:
        if len(blob) == pin['size'] and digest == pin['sha256']:
            return pin['loader_version']
    raise ValueError('文件与 YILink 锁定的加载器大小或 SHA-256 不符')


if __name__ == '__main__':
    import argparse
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('loader', type=Path)
    cli.add_argument('--manifest', type=Path)
    args = cli.parse_args()
    version = verify_loader(args.loader)
    expected = next(p for p in pins() if version == p['loader_version'])
    if args.manifest and json.loads(args.manifest.read_bytes()) != expected:
        cli.error('发布清单与内置版本不符')
    print('YILoader', version)
