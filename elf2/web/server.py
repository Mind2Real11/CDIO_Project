#!/usr/bin/env python3
"""Loopback-only authenticated web adapter for the C++ smart-lock backend."""
import http.cookies
import http.server
import json
import os
import secrets
import socket
import threading
import time
from pathlib import Path
from urllib.parse import urlsplit, parse_qs

ROOT = Path(__file__).resolve().parent
MAX_BODY = 3 * 1024 * 1024
SESSIONS = {}
SESSION_LOCK = threading.Lock()
STREAM_SLOTS = threading.BoundedSemaphore(3)
STATIC_FILES = {
    '/': ('index.html', 'text/html'),
    '/app.js': ('app.js', 'text/javascript'),
    '/style.css': ('style.css', 'text/css'),
    '/monitor': ('monitor.html', 'text/html'),
    '/monitor.css': ('monitor.css', 'text/css'),
    '/monitor.js': ('monitor.js', 'text/javascript'),
}

class Backend:
    def __init__(self):
        self.socket = socket.create_connection(('127.0.0.1', int(os.environ.get('SMART_LOCK_CONTROL_PORT', '19481'))), timeout=6)
        self.socket.settimeout(8)
        self.file = self.socket.makefile('rb')
        self.lock = threading.Lock()
    def request(self, op, **kwargs):
        with self.lock:
            self.socket.sendall((json.dumps(dict(op=op, id=1, **kwargs), ensure_ascii=False) + '\n').encode())
            result = self.file.readline(4 * 1024 * 1024)
            if not result:
                raise ConnectionError('backend disconnected')
            return json.loads(result)
    def close(self):
        try: self.file.close(); self.socket.close()
        except OSError: pass

class Handler(http.server.BaseHTTPRequestHandler):
    server_version = 'SmartLock/1.0'
    def log_message(self, fmt, *args):
        pass
    def headers_common(self, code, kind='application/json; charset=utf-8', cookie=None):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
        self.send_header('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; base-uri 'none'; frame-ancestors 'none'")
        self.send_header('Referrer-Policy', 'no-referrer')
        if cookie: self.send_header('Set-Cookie', cookie)
        self.end_headers()
    def send_json(self, code, data, cookie=None):
        self.headers_common(code, cookie=cookie)
        self.wfile.write(json.dumps(data, ensure_ascii=False).encode())
    def serve_static(self, path, local_monitor=False):
        name, kind = STATIC_FILES[path]
        content = (ROOT / name).read_bytes()
        if local_monitor and name == 'monitor.html':
            content = content.replace(b'data-access="admin"', b'data-access="local"', 1)
        self.headers_common(200, kind + '; charset=utf-8')
        self.wfile.write(content)
    def safe_host(self):
        host = self.headers.get('Host', '')
        # The forwarded port may differ from 19483; only literal loopback names are accepted.
        name, sep, port = host.rpartition(':')
        return bool(sep and name in ('127.0.0.1', 'localhost') and port.isdigit() and 1 <= int(port) <= 65535)
    def same_origin(self):
        return self.headers.get('Origin', '') == 'http://' + self.headers.get('Host', '')
    def body(self):
        try: size = int(self.headers.get('Content-Length', '-1'))
        except ValueError: raise ValueError('请求无效')
        if size < 0 or size > MAX_BODY: raise ValueError('图片过大或请求无效')
        data = json.loads(self.rfile.read(size))
        if not isinstance(data, dict): raise ValueError('请求无效')
        return data
    def session(self, require_csrf=True):
        cookie = http.cookies.SimpleCookie()
        try: cookie.load(self.headers.get('Cookie', ''))
        except http.cookies.CookieError: return None
        key = cookie.get('lock_session')
        if not key: return None
        with SESSION_LOCK:
            now = time.monotonic()
            for token, entry in list(SESSIONS.items()):
                if entry['expires'] < now:
                    entry['backend'].close(); del SESSIONS[token]
            entry = SESSIONS.get(key.value)
            if not entry or (require_csrf and not secrets.compare_digest(self.headers.get('X-CSRF-Token', ''), entry['csrf'])):
                return None
            return entry
    def stream_video(self, entry=None):
        if not STREAM_SLOTS.acquire(blocking=False):
            return self.send_json(503, {'error': '观看人数已达上限'})
        try:
            port = int(os.environ.get('SMART_LOCK_VIDEO_PORT', '19482'))
            try:
                upstream = socket.create_connection(('127.0.0.1', port), timeout=4)
            except OSError:
                return self.send_json(503, {'error': '板端视频服务未连接'})
            with upstream, upstream.makefile('rb') as stream:
                self.connection.settimeout(4)
                self.headers_common(200, 'multipart/x-mixed-replace; boundary=frame')
                next_frame = 0
                while True:
                    prefix = stream.read(4)
                    if len(prefix) != 4:
                        break
                    length = int.from_bytes(prefix, 'big')
                    if not 0 < length <= 2 * 1024 * 1024:
                        break
                    jpeg = stream.read(length)
                    if len(jpeg) != length:
                        break
                    now = time.monotonic()
                    if entry is not None:
                        with SESSION_LOCK:
                            if now >= entry['expires'] or SESSIONS.get(entry['token']) is not entry:
                                break
                    if now < next_frame:
                        continue
                    self.wfile.write(b'--frame\r\nContent-Type: image/jpeg\r\nContent-Length: ' +
                                     str(length).encode('ascii') + b'\r\n\r\n' + jpeg + b'\r\n')
                    next_frame = now + 1 / 15
        except (OSError, ValueError):
            pass
        finally:
            STREAM_SLOTS.release()

    def do_GET(self):
        if not self.safe_host(): return self.send_json(400, {'error':'无效地址'})
        path = urlsplit(self.path)
        if path.path in STATIC_FILES:
            return self.serve_static(path.path)
        if path.path == '/api/monitor/stream':
            if self.headers.get('Sec-Fetch-Site', 'none') not in ('same-origin', 'none'):
                return self.send_json(403, {'error': '来源不允许'})
            entry = self.session(require_csrf=False)
            if not entry:
                return self.send_json(401, {'error': '请先登录'})
            return self.stream_video(entry)
        entry = self.session()
        if not entry: return self.send_json(401, {'error':'请先登录'})
        try:
            if path.path == '/api/faces': result = entry['backend'].request('faces')
            elif path.path == '/api/job': result = entry['backend'].request('photo_job', job_id=parse_qs(path.query).get('id',[''])[0])
            elif path.path == '/api/monitor/state': result = entry['backend'].request('state')
            else: return self.send_json(404, {'error':'接口不存在'})
            self.send_json(200, result)
        except (OSError, ValueError, ConnectionError): self.send_json(503, {'error':'板端服务已断开，请重新登录'})
    def do_POST(self):
        if not self.safe_host() or not self.same_origin(): return self.send_json(403, {'error':'来源不允许'})
        try: data = self.body()
        except (ValueError, json.JSONDecodeError, UnicodeDecodeError): return self.send_json(400, {'error':'请求无效或图片过大'})
        path = urlsplit(self.path).path
        if path == '/api/login':
            backend = None
            try:
                backend = Backend(); result = backend.request('web_login', password=str(data.get('password','')))
                if not result.get('ok'):
                    backend.close(); return self.send_json(401, {'error':result.get('error','登录失败')})
                token, csrf = secrets.token_urlsafe(32), secrets.token_urlsafe(32)
                with SESSION_LOCK: SESSIONS[token] = {'backend':backend, 'csrf':csrf, 'token':token, 'expires':time.monotonic()+580}
                return self.send_json(200, {'ok':True, 'csrf':csrf}, 'lock_session='+token+'; HttpOnly; SameSite=Strict; Path=/; Max-Age=580')
            except (OSError, ValueError, ConnectionError):
                if backend: backend.close()
                return self.send_json(503, {'error':'无法连接门锁后台'})
        entry = self.session()
        if not entry: return self.send_json(401, {'error':'登录已过期'})
        try:
            if path == '/api/rename': result = entry['backend'].request('rename_face', face_id=str(data.get('id','')), name=str(data.get('name','')))
            elif path == '/api/delete': result = entry['backend'].request('remove_face', face_id=str(data.get('id','')))
            elif path == '/api/photo': result = entry['backend'].request('photo_add', name=str(data.get('name','')), image=str(data.get('image','')))
            elif path == '/api/logout':
                entry['backend'].request('logout'); entry['backend'].close()
                with SESSION_LOCK:
                    for key, value in list(SESSIONS.items()):
                        if value is entry: del SESSIONS[key]
                return self.send_json(200, {'ok':True}, 'lock_session=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0')
            else: return self.send_json(404, {'error':'接口不存在'})
            self.send_json(200, result)
        except (OSError, ValueError, ConnectionError): self.send_json(503, {'error':'板端服务已断开，请重新登录'})

class LocalMonitorHandler(Handler):
    """Serve only the read-only monitor on a separate loopback listener."""

    def do_GET(self):
        if not self.safe_host():
            return self.send_json(400, {'error': '无效地址'})
        path = urlsplit(self.path).path
        if path in ('/', '/monitor', '/monitor.js', '/monitor.css'):
            return self.serve_static('/monitor' if path == '/' else path, local_monitor=True)
        if path not in ('/api/monitor/state', '/api/monitor/stream'):
            return self.send_json(404, {'error': '接口不存在'})
        if self.headers.get('Sec-Fetch-Site', 'none') not in ('same-origin', 'none'):
            return self.send_json(403, {'error': '来源不允许'})
        if path == '/api/monitor/stream':
            return self.stream_video()

        backend = None
        try:
            backend = Backend()
            result = backend.request('state')
        except (OSError, ValueError):
            return self.send_json(503, {'error': '板端服务暂时不可用'})
        finally:
            if backend is not None:
                backend.close()
        return self.send_json(200, result)

    def do_POST(self):
        return self.send_json(405, {'error': '本机监控只提供查看'})


if __name__ == '__main__':
    local_monitor = os.environ.get('SMART_LOCK_WEB_MODE') == 'local-monitor'
    default_port = '19484' if local_monitor else '19483'
    port = int(os.environ.get('SMART_LOCK_WEB_PORT', default_port))
    handler = LocalMonitorHandler if local_monitor else Handler
    http.server.ThreadingHTTPServer(('127.0.0.1', port), handler).serve_forever()
