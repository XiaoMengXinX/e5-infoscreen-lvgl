"""Build the LuCI files embedded in the optional ARM64 executable."""
import hashlib
import os
from pathlib import Path
import subprocess
import urllib.request
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
WHEEL = 'websockets-15.0.1-py3-none-any.whl'
URL = 'https://files.pythonhosted.org/packages/fa/a8/5b41e0da817d64113292ab1f8247140aac61cbf6cfd085d6a0fa77f4984f/'
SHA256 = 'f7a866fbc1e97b5c617ee4116daaa09b722101d4a3c170c787450ba409f9736f'


def bridge(cache, target):
    wheel = cache / WHEEL
    if not wheel.exists():
        urllib.request.urlretrieve(URL + WHEEL, wheel.with_suffix('.part'))
        wheel.with_suffix('.part').replace(wheel)
    if hashlib.sha256(wheel.read_bytes()).hexdigest() != SHA256:
        raise ValueError('Checksum mismatch: ' + WHEEL)
    with zipfile.ZipFile(wheel) as src, zipfile.ZipFile(target, 'w') as dst:
        def add(name, data):
            dst.writestr(zipfile.ZipInfo(name), data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)

        add('__main__.py', (ROOT / 'remote/bridge.py').read_bytes())
        for name in src.namelist():
            if name.endswith('/LICENSE') or (name.endswith('.py') and not name.startswith(
                    ('websockets/legacy/', 'websockets/sync/'))):
                add(name, src.read(name))


def generate(out, lvgl, cache):
    sdk = Path(os.environ['WASI_SDK_PATH']).resolve()
    build = out / 'wasm'
    subprocess.run(['cmake', '-S', ROOT / 'remote', '-B', build, '-DCMAKE_BUILD_TYPE=Release',
                    f'-DCMAKE_TOOLCHAIN_FILE={sdk}/share/cmake/wasi-sdk-p1.cmake',
                    f'-DLVGL_DIR={lvgl}'], check=True)
    subprocess.run(['cmake', '--build', build, '--parallel'], check=True)
    site = out / 'root'
    assets = site / 'www/luci-static/resources/e5-remote'
    assets.mkdir(parents=True, exist_ok=True)
    (assets / 'renderer.wasm').write_bytes((build / 'renderer.wasm').read_bytes())
    (site / 'usr/libexec').mkdir(parents=True, exist_ok=True)
    bridge(cache, site / 'usr/libexec/e5-remote.pyz')
    sources = ROOT / 'luci-app-e5-remote'
    files = [assets / 'renderer.wasm', site / 'usr/libexec/e5-remote.pyz']
    for base, dest in [(sources / 'htdocs', site / 'www'), (sources / 'root', site)]:
        for path in sorted(base.rglob('*')):
            if not path.is_file() or path.name.startswith('.'):
                continue
            target = dest / path.relative_to(base)
            data = path.read_bytes()
            # uhttpd serves .js with the JavaScript MIME type required by module imports.
            if path.suffix in ('.mjs', '.js'):
                target = target.with_suffix('.js')
                data = data.replace(b'.mjs', b'.js')
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            files.append(target)

    with (out / 'gen/remote_files.h').open('w') as header:
        for path in files:
            data = path.read_bytes()
            blob = zlib.compress(data, 9)
            print('    {"/%s", %d, %d, (const unsigned char[]){' %
                  (path.relative_to(site), len(data), len(blob)), file=header)
            for pos in range(0, len(blob), 32):
                print(','.join(map(str, blob[pos:pos + 32])) + ',', file=header)
            print('    }},', file=header)
