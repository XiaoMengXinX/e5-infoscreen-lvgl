"""One LuCI-authorized WebSocket, started on demand by the LuCI controller."""
import asyncio
import base64
import fcntl
import json
import os
from pathlib import Path
import secrets
import socket
import ssl
import struct
import subprocess
import sys

from websockets.asyncio.server import serve
from websockets.exceptions import ConnectionClosed


def tls_context():
    def read(option):
        name = subprocess.run(['uci', '-q', 'get', 'uhttpd.main.' + option],
                              text=True, stdout=subprocess.PIPE).stdout.strip()
        if not name:
            name = '/etc/uhttpd.' + ('crt' if option == 'cert' else 'key')
        return Path(name).read_bytes()

    def pem(data, kind):
        if data.startswith(b'-----BEGIN'):
            return data
        return b'-----BEGIN %s-----\n%s-----END %s-----\n' % (kind, base64.encodebytes(data), kind)

    # uhttpd's px5g writes DER. Keep the PEM conversion in anonymous memory.
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    cert, key = read('cert'), read('key')
    for kind in (b'PRIVATE KEY', b'EC PRIVATE KEY', b'RSA PRIVATE KEY'):
        with os.fdopen(os.memfd_create('e5-remote'), 'wb') as f:
            f.write(pem(cert, b'CERTIFICATE') + b'\n' + pem(key, kind))
            f.flush()
            try:
                ctx.load_cert_chain('/proc/self/fd/%d' % f.fileno())
                return ctx
            except ssl.SSLError:
                if kind == b'RSA PRIVATE KEY':
                    raise


async def check_session(sid):
    # Recheck logout without putting the LuCI cookie in a URL or command line.
    check = """import { stdin } from 'fs';
import { connect } from 'ubus';
let s = connect().call('session', 'get', { ubus_rpc_session: stdin.read(32) });
exit(s?.values?.username == 'root' ? 0 : 1);"""
    while True:
        await asyncio.sleep(30)
        proc = await asyncio.create_subprocess_exec('ucode', '-e', check, stdin=asyncio.subprocess.PIPE)
        await proc.communicate(sid.encode())
        if proc.returncode:
            return


async def send_frames(ws, reader):
    while True:
        size, = struct.unpack('<I', await reader.readexactly(4))
        await ws.send(await reader.readexactly(size))


async def receive_commands(ws, writer):
    async for command in ws:
        if not isinstance(command, str) or any(c in command for c in '\r\n\0'):
            return
        writer.write(command.encode() + b'\n')
        await writer.drain()


async def run(sock, origin, peer, ticket, sid, tls):
    claimed = asyncio.Event()
    finished = asyncio.Event()

    async def handle(ws):
        if ws.remote_address[0] != peer or ws.request.path != '/e5-remote/ws':
            return
        try:
            proof = await asyncio.wait_for(ws.recv(), 10)
        except (TimeoutError, ConnectionClosed):
            return
        if claimed.is_set() or not isinstance(proof, str) or not secrets.compare_digest(proof.encode(), ticket.encode()):
            return
        claimed.set()
        try:
            with open('/var/run/e5-remote.lock', 'w') as lock:
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except BlockingIOError:
                    await ws.close(4001, 'busy')
                    return
                reader, writer = await asyncio.open_unix_connection('/var/run/e5-remote.sock')
                tasks = [asyncio.create_task(coro) for coro in (
                    send_frames(ws, reader), receive_commands(ws, writer), check_session(sid))]
                try:
                    await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
                finally:
                    writer.close()
                    for task in tasks:
                        task.cancel()
                    await asyncio.gather(*tasks, return_exceptions=True)
        finally:
            finished.set()

    async with serve(handle, sock=sock, origins=[origin], ssl=tls, compression=None, max_size=64,
                     open_timeout=10, close_timeout=2) as server:
        try:
            await asyncio.wait_for(claimed.wait(), 10)
        except TimeoutError:
            return
        server.close(close_connections=False)
        await finished.wait()


def main():
    request = json.load(sys.stdin)
    secure = request['secure']
    origin = ('https://' if secure else 'http://') + request['host']
    if not Path('/var/run/e5-remote.sock').is_socket():
        raise RuntimeError('LVGL is offline')
    addr = request['addr']
    tls = tls_context() if secure else None
    sock = socket.create_server((addr, 0), family=socket.AF_INET6 if ':' in addr else socket.AF_INET)
    ticket = secrets.token_hex(32)
    if os.fork():
        print(json.dumps({'port': sock.getsockname()[1], 'ticket': ticket}))
        return
    os.setsid()
    with open(os.devnull, 'r+b') as null:
        for fd in (0, 1, 2):
            os.dup2(null.fileno(), fd)
    os.environ.clear()
    os.environ['PATH'] = '/usr/sbin:/usr/bin:/sbin:/bin'
    asyncio.run(run(sock, origin, request['peer'], ticket, request['sid'], tls))


if __name__ == '__main__':
    main()
