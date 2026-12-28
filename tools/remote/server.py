# /// script
# requires-python = ">=3.11"
# dependencies = ["aiohttp>=3.10,<4"]
# ///
"""Serve the local LVGL simulator and its WebAssembly renderer."""
import argparse
import asyncio
from ipaddress import IPv4Address, IPv4Interface
import os
from pathlib import Path
import re
import signal
import socket
import struct

from aiohttp import WSMsgType, web

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WASM = ROOT / 'out/remote/build/renderer.wasm'
LUCI = ROOT / 'out/remote/luci/site'
RESOURCES = ROOT / 'luci-app-e5-remote/htdocs/luci-static/resources'
PANEL = '/luci-static/resources/e5-remote'
VIEW = '/cgi-bin/luci/admin/modem/remote'
SOCKETS = web.AppKey('sockets', set)


async def send_frames(reader, ws):
    while True:
        header = await reader.readexactly(4)
        length, = struct.unpack('<I', header)
        await ws.send_bytes(await reader.readexactly(length))


async def receive_commands(ws, writer):
    async for message in ws:
        if message.type != WSMsgType.TEXT or not re.fullmatch(r'[^\r\n\0]+', message.data):
            await ws.close(code=1008, message=b'Invalid command')
            return
        writer.write((message.data + '\n').encode())
        await writer.drain()


async def bridge(ws, reader, writer):
    tasks = [asyncio.create_task(send_frames(reader, ws)),
             asyncio.create_task(receive_commands(ws, writer))]
    try:
        done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        for task in done:
            task.result()
    except (asyncio.IncompleteReadError, ConnectionError):
        pass
    finally:
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)


async def simulate(ws, page, size, window):
    parent, child = socket.socketpair()
    with child:
        reader, writer = await asyncio.open_unix_connection(sock=parent)
        fd = child.fileno()
        env = dict(os.environ, PREVIEW_REMOTE_FD=str(fd))
        env.pop('PREVIEW_TRACE', None)  # Trace output takes precedence over the socket.
        try:
            process = await asyncio.create_subprocess_exec(
                'python3', 'tools/preview.py', '--no-build', '--remote', page, '--size', size,
                *(['--window'] if window else []), cwd=ROOT, env=env, pass_fds=(fd,), start_new_session=True,
            )
        except BaseException:
            writer.close()
            raise
    try:
        await bridge(ws, reader, writer)
    finally:
        writer.close()
        # Allow preview.py to remove its temporary directory after EOF.
        try:
            await asyncio.wait_for(process.wait(), timeout=1)
        except TimeoutError:
            if process.returncode is None:
                os.killpg(process.pid, signal.SIGKILL)
            await process.wait()


async def websocket(request):
    if request.headers.getall('Origin', []) != [f'http://{request.host}']:
        raise web.HTTPForbidden()
    page = request.query.get('page', 'overview')
    size = request.query.get('size', '320x480')
    if not re.fullmatch('[a-z]+', page) or size not in ('320x480', '240x320'):
        raise web.HTTPBadRequest()
    ws = web.WebSocketResponse()
    await ws.prepare(request)
    sockets = request.app[SOCKETS]
    sockets.add(ws)
    try:
        await simulate(ws, page, size, request.query.get('window') == '1')
    finally:
        sockets.remove(ws)
        await ws.close()
    return ws


async def shutdown(app):
    await asyncio.gather(*(ws.close(code=1001) for ws in app[SOCKETS]))


async def preview_rpc(request):
    # LuCI probes capabilities and optional preload modules when it starts.
    try:
        calls = await request.json()
    except ValueError:
        raise web.HTTPBadRequest() from None

    def reply(call):
        if not isinstance(call, dict):
            raise web.HTTPBadRequest()
        if call.get('method') == 'list':
            result = []
        else:
            args = call.get('params')
            if call.get('method') != 'call' or not isinstance(args, list):
                raise web.HTTPBadRequest()
            if args[1:3] == ['file', 'list']:
                result = [0, {'entries': []}]
            elif args[1:3] == ['uci', 'get']:
                result = [0, {'values': {}}]
            elif args[1:3] == ['luci', 'getFeatures']:
                result = [0, {}]
            else:
                result = [4]  # UBUS_STATUS_NOT_FOUND
        return {'jsonrpc': '2.0', 'id': call.get('id'), 'result': result}

    return web.json_response([reply(c) for c in calls] if isinstance(calls, list) else reply(calls))


def create_app(interface, bundle=False):
    hosts = {str(interface.ip)}
    if interface.ip.is_loopback:
        hosts.add('localhost')

    @web.middleware
    async def restrict_access(request, handler):
        port = request.transport.get_extra_info('sockname')[1]
        suffix = '' if port == 80 else f':{port}'
        if IPv4Address(request.remote) not in interface.network or request.host not in {
            host + suffix for host in hosts
        }:
            raise web.HTTPForbidden()
        return await handler(request)

    app = web.Application(middlewares=[restrict_access])
    app[SOCKETS] = set()
    app.on_shutdown.append(shutdown)
    app.router.add_get('/e5-remote/ws', websocket)
    resources = ROOT / 'out/remote/linux/root/www/luci-static/resources' if bundle else RESOURCES
    panel = resources / 'e5-remote'
    files = {'/': HERE / 'index.html', PANEL + '/renderer.wasm': panel / 'renderer.wasm' if bundle else WASM,
             '/luci-static/resources/view/e5-remote.js': resources / 'view/e5-remote.js',
             PANEL + '/panel.css': panel / 'panel.css'}
    for module in ('panel', 'session', 'renderer'):
        name = module + ('.js' if bundle else '.mjs')
        files[PANEL + '/' + name] = panel / name
    if bundle:
        files[PANEL + '/panel.mjs'] = panel / 'panel.js'  # Standalone simulator entry point.
    if (LUCI / 'preview.html').is_file():
        files[VIEW] = LUCI / 'preview.html'
        files['/cgi-bin/luci/admin/menu'] = LUCI / 'menu.json'
        files['/cgi-bin/luci/admin/translations/zh-cn'] = LUCI / 'translations.js'
        app.router.add_post('/ubus/{method:.*}', preview_rpc)
        async def simulator_session(request):
            return web.json_response(None)

        app.router.add_post(VIEW + '/connect', simulator_session)
        async def redirect(request):
            raise web.HTTPFound(VIEW)

        for path in ('/cgi-bin/luci', '/cgi-bin/luci/admin', '/cgi-bin/luci/admin/modem'):
            app.router.add_get(path, redirect)

    async def asset(request):
        if request.path == '/' and VIEW not in files:
            html = files['/'].read_text()
            return web.Response(text=html.replace('<button formaction=', '<button hidden formaction='),
                                content_type='text/html')
        response = web.FileResponse(files[request.path], headers={'Cache-Control': 'no-store'})
        if request.path.endswith('/translations/zh-cn'):
            response.content_type = 'application/javascript'
        return response

    for path in files:
        app.router.add_get(path, asset)
    if VIEW in files:
        app.router.add_static('/luci-static', LUCI / 'luci-static')
    return app


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bundle', action='store_true', help='Serve the assets from build.py --remote')
    parser.add_argument('--port', type=int, default=8765)
    parser.add_argument('--bind', type=IPv4Interface, default='127.0.0.1/8',
                        help='Listen on this IPv4 address and allow clients in its CIDR subnet')
    args = parser.parse_args()
    web.run_app(create_app(args.bind, args.bundle), host=str(args.bind.ip), port=args.port)
