"""Preview the UI in a macOS window or render a PNG with device fonts and local API replies."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build

ROOT = build.OUT / 'preview'
NATIVE = build.OUT / 'macos/e5-preview'
FONTS = ROOT / 'fonts'
FILES = ('e5-noto/NotoSansCJK-Regular.ttc', 'e5-noto/NotoSansCJK-Bold.ttc', 'ttf-dejavu/DejaVuSans.ttf')


def fetch_fonts(host):
    with tempfile.TemporaryDirectory(dir=ROOT) as directory:
        paths = ['/usr/share/fonts/' + name for name in FILES]
        ssh = ['ssh', host]
        hashes = subprocess.check_output(ssh + ['sha256sum ' + ' '.join(paths)], text=True)
        expected = {path: digest for digest, path in (line.split() for line in hashes.splitlines())}
        for name, path in zip(FILES, paths):
            local = Path(directory) / name
            local.parent.mkdir(exist_ok=True)
            with local.open('wb') as output:
                subprocess.run(ssh + ['cat ' + path], stdout=output, check=True)
            digest = hashlib.sha256()
            with local.open('rb') as data:
                for block in iter(lambda: data.read(1024 * 1024), b''):
                    digest.update(block)
            if digest.hexdigest() != expected[path]:
                sys.exit('Font checksum mismatch: ' + path)
            print(digest.hexdigest(), name)
        for name in FILES:
            target = FONTS / name
            target.parent.mkdir(parents=True, exist_ok=True)
            (Path(directory) / name).replace(target)


def build_native():
    directory = build.OUT / 'macos'
    gen = directory / 'gen'
    build.generate_headers(gen)
    deps = build.OUT / 'deps'
    deps.mkdir(exist_ok=True)
    options = []
    for name, source in build.SOURCES.items():
        path = deps / source[3]
        if not path.is_dir():
            subprocess.run(['tar', '-xzf', build.fetch(name), '-C', deps], check=True)
        options.append(f'-D{name.upper()}_DIR={path}')
    prefix = subprocess.check_output(['brew', '--prefix'], text=True).strip()
    subprocess.run(['cmake', '-S', build.HERE, '-B', directory, '-DCMAKE_BUILD_TYPE=Release',
                    f'-DCMAKE_PREFIX_PATH={prefix}', f'-DGEN_DIR={gen}', *options], check=True)
    subprocess.run(['cmake', '--build', directory, '--target', 'e5-preview', '--parallel'], check=True)
    return NATIVE


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('page', nargs='?', default='overview',
                        choices='overview signal traffic sms hotspot device details settings apps lock phone'.split())
    parser.add_argument('actions', nargs='*', help='tap:X,Y swipe:X,Y,X,Y key:NAME wait:MS')
    parser.add_argument('--fonts-from', metavar='USER@HOST', help='refresh the font cache over SSH')
    parser.add_argument('--data', type=Path, help='JSON object keyed by API path')
    parser.add_argument('--size', default='320x480', metavar='WIDTHxHEIGHT')
    parser.add_argument('--profile', default='lym10k', help='device profile for model-specific UI')
    parser.add_argument('--sleeping', action='store_true', help='simulate an automatically sleeping hotspot')
    parser.add_argument('--no-build', action='store_true', help='reuse the last preview binary')
    parser.add_argument('--window', action='store_true', help='open an interactive macOS window')
    parser.add_argument('--remote', action='store_true', help='use the socket in PREVIEW_REMOTE_FD on macOS')
    parser.add_argument('--docker', action='store_true', help='use the Linux screenshot container on macOS')
    parser.add_argument('-o', '--output', type=Path, default=ROOT / 'screen.png')
    args = parser.parse_intermixed_args()
    native = sys.platform == 'darwin' and not args.docker
    if args.window and not native:
        parser.error('--window requires native macOS preview')
    pass_fds = ()
    if args.remote:
        if not native:
            parser.error('--remote requires native macOS preview')
        fd = os.environ.get('PREVIEW_REMOTE_FD', '')
        if not (fd.isascii() and fd.isdecimal()):
            parser.error('--remote requires a numeric PREVIEW_REMOTE_FD')
        try:
            remote_fd = int(fd)
            mode = os.fstat(remote_fd).st_mode
        except (ValueError, OverflowError, OSError):
            parser.error('Invalid PREVIEW_REMOTE_FD')
        if not stat.S_ISSOCK(mode):
            parser.error('PREVIEW_REMOTE_FD must refer to a socket')
        pass_fds = (remote_fd,)
    width, _, height = args.size.partition('x')
    if not (width.isdecimal() and height.isdecimal() and 0 < int(width) <= 65535 and
            0 < int(height) <= 65535 and int(width) * int(height) * 4 < 2**32):
        parser.error('Invalid display size: ' + args.size)
    ROOT.mkdir(parents=True, exist_ok=True)
    if args.fonts_from:
        fetch_fonts(args.fonts_from)
    if not all((FONTS / name).is_file() for name in FILES):
        parser.error('Run once with --fonts-from root@DEVICE')
    replies = json.loads((Path(__file__).parent / 'preview/default.json').read_text(encoding='utf-8'))
    if args.data:
        replies.update(json.loads(args.data.read_text(encoding='utf-8')))
    if args.sleeping:
        replies['/status'].setdefault('wifi', {}).update(enabled=True, up=False, state='failed')
    binary = NATIVE if native else build.OUT / 'e5-preview'
    if not args.no_build:
        os.environ.setdefault('LVGL_MAINTAINER', 'XiaoMengXinX')
        binary = build_native() if native else build.build(preview=True)
    if not binary.exists():
        parser.error('Run without --no-build first')
    if not args.remote:
        args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT) as directory:
        work = Path(directory)
        (work / 'responses.json').write_text(json.dumps(replies, ensure_ascii=False), encoding='utf-8')
        if replies.get('/plugins/phone/history') is not None:
            (work / 'history').touch()
        if args.sleeping:
            (work / 'sleep.json').write_text('{}')
        arguments = [width, height, args.page, *args.actions]
        if native:
            (work / 'fonts').symlink_to(FONTS)
            env = dict(os.environ, PREVIEW_PROFILE=args.profile)
            if not args.remote:
                env.pop('PREVIEW_REMOTE_FD', None)
            if env.get('PREVIEW_TRACE'):
                env['PREVIEW_TRACE'] = str(Path(env['PREVIEW_TRACE']).resolve())
            if args.window:
                env['PREVIEW_WINDOW'] = str(args.output.resolve())
            subprocess.run([binary, *arguments], cwd=work, env=env, pass_fds=pass_fds, check=True)
            if args.window or args.remote:
                return
        else:
            render_docker(work, binary, args, arguments)
        shutil.copyfile(work / 'screen.png', args.output)
    print(args.output.resolve())


def render_docker(work, binary, args, arguments):
    (work / 'profile').write_text(args.profile + '\n', encoding='utf-8')
    stub = work / 'unavailable'
    stub.write_text('#!/bin/sh\nexit 1\n')
    stub.chmod(0o755)
    mounts = ['-v', f'{work}:/preview', '-v', f'{binary}:/preview-ui:ro', '-v', f'{stub}:/usr/bin/uci:ro',
              '-v', f'{FONTS}:/usr/share/fonts:ro', '-v', f'{work}/profile:/etc/e5/device-profile:ro']
    if (work / 'history').exists():
        mounts += ['-v', f'{work}/history:/usr/libexec/e5-call-history:ro']
    if args.sleeping:
        mounts += ['-v', f'{work}/sleep.json:/run/unisoc-wifi-sleep/sleep.json:ro']
    subprocess.run(['docker', 'run', '--rm', '--network', 'none', '--platform', 'linux/arm64',
                    '-e', 'TZ=' + os.environ.get('TZ', 'CST-8'),
                    '-w', '/preview', *mounts, build.image(), '/preview-ui', *arguments], check=True)


if __name__ == '__main__':
    main()
