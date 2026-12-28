#!/usr/bin/env python3
"""The player's download (app/bb10/fetch.c, by which Megler updates itself) tried on a PC, in WSL or Linux:

    python3 tools/test-fetch.py [a folder to work in]

It is built with BearSSL's source (build/bearssl, tools/build-bearssl-qnx.sh brings it) and its waits made short, and asks an HTTPS server
of this script's own, whose certificate is of an authority made here: connections cut at random places, servers that go on from where it was
and servers that do not, answers in pieces, redirects, a server that falls silent, a full disk, a wrong sum, an authority nobody knows.
"""
import glob, hashlib, os, random, ssl, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser('~/fetchtest'))
os.makedirs(WORK, exist_ok=True)
random.seed(7)
DATA = random.Random(1).randbytes(3_000_017)
SUM = hashlib.sha256(DATA).hexdigest()


def run(*cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)
    return r.returncode, r.stdout


def build():
    bear = os.path.join(ROOT, 'build/bearssl/bearssl-0.6')
    lib, exe = os.path.join(WORK, 'libbearssl.a'), os.path.join(WORK, 'fetch')
    if not os.path.exists(lib):
        o = os.path.join(WORK, 'o')
        os.makedirs(o, exist_ok=True)
        src = glob.glob(bear + '/src/**/*.c', recursive=True)
        parts = [src[i::8] for i in range(8)]
        ps = [subprocess.Popen(['gcc', '-O2', '-w', '-c', '-I' + bear + '/inc', '-I' + bear + '/src'] + p, cwd=o) for p in parts]
        if any(p.wait() for p in ps): sys.exit('BearSSL did not build')
        run('ar', 'cr', lib, *glob.glob(o + '/*.o'))
    main = os.path.join(WORK, 'main.c')
    open(main, 'w').write('#include "fetch.h"\n#include <stdarg.h>\n#include <stdio.h>\n#include <string.h>\n'
                          'void player_log(const char *f, ...) { va_list a; va_start(a, f); fputs("log: ", stdout); vprintf(f, a); putchar(10); va_end(a); }\n'
                          'int main(int c, char **v) { (void)c; return player_fetch(v[1], v[2], strcmp(v[3], "-") ? v[3] : 0, v[4]); }\n')
    code, said = run('gcc', '-g', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-D_GNU_SOURCE', '-DMG_HAVE_BEARSSL=1', '-DFETCH_WAITS_S=1', '-DFETCH_PAUSE_MS=15', '-DFETCH_LOOK_MS=400', '-DFETCH_WORTH_S=3',
                     '-I' + ROOT + '/app/bb10', '-I' + bear + '/inc', main, ROOT + '/app/bb10/fetch.c', lib, '-o', exe)
    print('fetch.c: ' + ('did not build' if code else 'built') + (', with warnings' if 'warning' in said else ''))
    if said: print(said[:3000])
    if code: sys.exit(1)
    return exe


def authority(name):
    d = os.path.join(WORK, name)
    os.makedirs(d, exist_ok=True)
    key, pem = os.path.join(d + '.key'), os.path.join(d, 'authority.0')
    if not os.path.exists(pem):
        run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '3650', '-subj', '/CN=Megler test ' + name, '-keyout', key, '-out', pem)
        csr, crt, ext = d + '.csr', d + '.crt', d + '.ext'
        run('openssl', 'req', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-subj', '/CN=localhost', '-keyout', d + '-server.key', '-out', csr)
        open(ext, 'w').write('subjectAltName=DNS:localhost\n')
        run('openssl', 'x509', '-req', '-in', csr, '-CA', pem, '-CAkey', key, '-CAcreateserial', '-days', '3650', '-extfile', ext, '-out', crt)
    return d


class Server(BaseHTTPRequestHandler):
    asked = []
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a): pass

    def head(self, code, headers):
        self.send_response(code)
        for k, v in headers.items(): self.send_header(k, v)
        self.end_headers()

    def cut(self):
        self.wfile.flush()
        self.close_connection = True
        self.connection.close()

    def do_GET(self):
        path, range_ = self.path, self.headers.get('Range')
        Server.asked.append((path, range_))
        self.close_connection = True
        at = int(range_[6:-1]) if range_ else 0
        n = len(DATA)
        what = path.split('/')[1]
        if what == 'plain': self.head(200, {'Content-Length': n}); self.wfile.write(DATA)
        elif what in ('nolength', 'brokenoff'):  # its end is the connection's, said by TLS or not
            self.head(200, {}); self.wfile.write(DATA if what == 'nolength' else DATA[:600_000]); self.wfile.flush()
            if what == 'nolength':
                try: self.connection.unwrap()
                except OSError: pass
        elif what in ('pieces', 'piecescut', 'piecesbad'):  # HTTP/1.1's chunks: whole, cut twice, and with a length that is none
            times = sum(1 for a in Server.asked if a[0] == path)
            self.head(200, {'Transfer-Encoding': 'chunked'})
            end, k = 700_000 if what == 'piecescut' and times < 3 else n, 0
            while k < end:
                part = DATA[k:k + random.choice((1, 15, 16, 4096, 70_000, 300_000))]
                self.wfile.write((random.choice(('%x', '%X', '%06x')) % len(part) + random.choice(('', ';its=name', ' ')) + '\r\n').encode() + part + b'\r\n')
                k += len(part)
                if what == 'piecesbad' and k > 100_000: self.wfile.write(b'what?\r\n'); break
            if end == n: self.wfile.write(b'0\r\n\r\n')
            self.cut()
        elif what == 'cut':                      # some of it a connection, and on from where it was
            some = random.randint(1, 700_000)
            self.head(206 if range_ else 200, {'content-length': n - at, 'content-range': 'bytes %d-%d/%d' % (at, n - 1, n)} if range_ else {'content-length': n})
            self.wfile.write(DATA[at:at + some])
            self.cut()
        elif what == 'deaf':                     # cut twice, and always from the beginning
            self.head(200, {'Content-Length': n})
            times = sum(1 for a in Server.asked if a[0] == path)
            self.wfile.write(DATA if times > 2 else DATA[:900_000])
            self.cut()
        elif what == 'elsewhere':                # goes on from another place than was asked
            if range_: self.head(206, {'Content-Length': n, 'Content-Range': 'bytes 0-%d/%d' % (n - 1, n)}); self.wfile.write(DATA)
            else: self.head(200, {'Content-Length': n}); self.wfile.write(DATA[:500_000]); self.cut()
        elif what == 'silent':                   # says nothing any more, once
            self.head(206 if range_ else 200, {'Content-Length': n - at, 'Content-Range': 'bytes %d-%d/%d' % (at, n - 1, n)})
            if range_: self.wfile.write(DATA[at:])
            else: self.wfile.write(DATA[:1_000_000]); self.wfile.flush(); time.sleep(2.5)
        elif what == 'ends':                     # half of it, and never more
            self.head(206 if range_ else 200, {'Content-Length': n - at, 'Content-Range': 'bytes %d-%d/%d' % (at, n - 1, n)})
            if not range_: self.wfile.write(DATA[:n // 2])
            self.cut()
        elif what == 'to': self.head(302, {'location': 'https://localhost:%d/%s' % (self.server.server_port, '/'.join(path.split('/')[2:])), 'Content-Length': 0})
        elif what == 'near': self.head(301, {'LOCATION': '/' + '/'.join(path.split('/')[2:]), 'Content-Length': 0})
        elif what == 'round': self.head(302, {'Location': '/round', 'Content-Length': 0})
        elif what == 'down': self.head(302, {'Location': 'http://localhost/plain', 'Content-Length': 0})
        elif what == 'none': self.head(404, {'Content-Length': 4}); self.wfile.write(b'none')
        elif what == 'trouble':                  # a server's own trouble in the middle of it
            times = sum(1 for a in Server.asked if a[0] == path)
            if times in (2, 3): self.head(503, {'Content-Length': 0})
            else:
                self.head(206 if range_ else 200, {'Content-Length': n - at, 'Content-Range': 'bytes %d-%d/%d' % (at, n - 1, n)})
                self.wfile.write(DATA[at:at + 1_600_000]); self.cut()
        elif what in ('slow', 'slowdeaf', 'slowever', 'expired'):  # 100 KB a second, for the first connections or for ever
            times = sum(1 for a in Server.asked if a[0] == path)
            if what == 'expired' and times == 2:
                self.head(403, {'Content-Length': 0})
                return
            if what == 'slowdeaf': self.head(200, {'Content-Length': n})
            else: self.head(206 if range_ else 200, {'Content-Length': n - at, 'Accept-Ranges': 'bytes', 'Content-Range': 'bytes %d-%d/%d' % (at, n - 1, n)})
            if what == 'slowdeaf': at = 0
            if times > 3 and what != 'slowever':
                self.wfile.write(DATA[at:])
                return
            try:
                while at < n:
                    part = 10_000 if what != 'slowdeaf' else 200_000
                    self.wfile.write(DATA[at:at + part]); self.wfile.flush()
                    at += part
                    if what != 'slowever' or times <= 8: time.sleep(0.05)
            except OSError: pass
        elif what == 'mute': self.connection.close()


def serve(name):
    s = ThreadingHTTPServer(('127.0.0.1', 0), Server)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(os.path.join(WORK, name + '.crt'), os.path.join(WORK, name + '-server.key'))
    s.socket = ctx.wrap_socket(s.socket, server_side=True)
    s.handle_error = lambda *a: None
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_port


exe = build()
ours, theirs = authority('ours'), authority('theirs')
port, other = serve('ours'), serve('theirs')
bad = 0


def case(what, path, good, want='', sum_=SUM, out='got', at=None):
    global bad
    f = '/dev/full' if out == 'full' else os.path.join(WORK, out)
    Server.asked.clear()
    began = time.time()
    code, said = run(exe, 'https://localhost:%d/%s' % (at or port, path), f, sum_, ours, timeout=60)
    ok = (code == 0) == good and want in said and 'Sanitizer' not in said and 'runtime error' not in said
    if good and ok: ok = open(f, 'rb').read() == DATA
    if not ok: bad += 1
    print('%s %-52s %5.1f s, %2d asked: %s' % ('  ok ' if ok else 'WRONG', what, time.time() - began, len(Server.asked), said.strip().split('\n')[-1][:130]))
    return said


case('all of it at once', 'plain', True)
case('no length said', 'nolength', True)
case('no length said, and it broke off', 'brokenoff', False, 'not the end of it')
for i in range(4): case('in pieces', 'pieces/%d' % i, True)
case('in pieces, and cut twice', 'piecescut/1', True, 'in 3 pieces')
case('in pieces, one of no length', 'piecesbad', False, 'in no known way')
for i in range(12): case('cut at random places, on from there', 'cut/%d' % i, True, 'pieces')
case('cut, always from the beginning', 'deaf/1', True, 'in 3 pieces')
case('cut, on from another place than asked', 'elsewhere', True, 'in 2 pieces')
case('silent for longer than it is waited for', 'silent', True, 'in 2 pieces')
case('trouble at the server meanwhile', 'trouble/1', True)
case('sent elsewhere, and cut there', 'to/to/cut/r', True, 'pieces')
case('sent elsewhere by a path alone', 'near/plain', True)
case('slow, and the fourth connection is not', 'slow/1', True, 'in 4 pieces')
case('always slow: enough of them tried, then taken as it is', 'slowever/1', True, 'in 9 pieces')
case('slow, and it begins from the beginning each time: kept', 'slowdeaf/1', True, 'should be: ')
case('its address not good any more meanwhile', 'to/expired/1', True, 'pieces')
case('half of it, and never more', 'ends', False, 'and no more')
case('sent round and round', 'round', False, 'too many redirects')
case('sent to a page that is not encrypted', 'down', False, 'not https')
case('not there', 'none', False, 'answered 404')
case('a server that ends every connection', 'mute', False, 'did not answer')
case('another sum', 'plain', False, 'not 000000000000', '0' * 64)
case('no sum asked for', 'plain', True, sum_='-')
case('a full disk', 'plain', False, 'no room', out='full')
case('a certificate of an authority nobody knows', 'plain', False, 'TLS with localhost failed', at=other)
case('nobody there', 'plain', False, 'no connection', at=1)
print('all right' if not bad else '%d WRONG' % bad)
sys.exit(1 if bad else 0)
