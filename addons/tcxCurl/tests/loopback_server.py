#!/usr/bin/env python3
"""Loopback-only HTTP fixture. Run alone for browser checks, or --run BINARY.

The browser page must be served on a different port to exercise /no-cors.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import socketserver
import subprocess
import threading
import time


class LoopbackServer(ThreadingHTTPServer):
    def server_bind(self):
        # Avoid HTTPServer's reverse-DNS lookup; the fixture is loopback only.
        socketserver.TCPServer.server_bind(self)
        self.server_name = '127.0.0.1'
        self.server_port = self.server_address[1]


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Access-Control-Allow-Methods', 'GET, HEAD, POST, PUT, PATCH, DELETE')
        self.send_header('Access-Control-Allow-Headers', 'Content-Type, X-Test')
        self.end_headers()

    def do_GET(self):
        route = self.path.split('?')[0]
        if route == '/slow':
            time.sleep(2)
        status = 404 if route == '/404' else 302 if route == '/redirect' else 200
        body = b'x' * 131073 if route == '/over-limit' else b'tcxCurl loopback OK'
        if self.command in ('POST', 'PUT', 'PATCH', 'DELETE'):
            length = int(self.headers.get('Content-Length', '0'))
            if length > 1024 * 1024:
                self.send_error(413)
                return
            body = self.rfile.read(length)
        self.send_response(status)
        if route != '/no-cors':
            self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('X-Test', 'visible')
        self.send_header('Access-Control-Expose-Headers', 'X-Test')
        if route == '/redirect':
            self.send_header('Location', '/200')
        # No Content-Length: the client must count bytes, not trust metadata.
        self.send_header('Connection', 'close')
        self.end_headers()
        try:
            if self.command != 'HEAD':
                self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    do_POST = do_PUT = do_PATCH = do_DELETE = do_HEAD = do_GET


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=0)
    parser.add_argument('--run', help='run the native tests-curl binary against this fixture')
    args = parser.parse_args()
    with LoopbackServer(('127.0.0.1', args.port), Handler) as server:
        url = f'http://127.0.0.1:{server.server_port}'
        print(url, flush=True)
        if args.run:
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                return subprocess.run([args.run, '--web-loopback', url], check=False).returncode
            finally:
                server.shutdown()
                thread.join()
        server.serve_forever()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
