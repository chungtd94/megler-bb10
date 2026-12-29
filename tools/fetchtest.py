"""What tools/test-fetch.py and tools/test-update.py have in common: BearSSL built for this computer, a program built with it, and HTTPS servers
whose certificate is of an authority made here."""
import glob, os, ssl, subprocess, sys, threading
from http.server import ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser('~/fetchtest'))
os.makedirs(WORK, exist_ok=True)
BEAR = os.path.join(ROOT, 'build/bearssl/bearssl-0.6')
ZLIB = os.path.join(ROOT, 'core/third_party/zlib')
# (The player's waits, made short.)
SHORT = ['-DFETCH_WAITS_S=1', '-DFETCH_PAUSE_MS=15', '-DFETCH_LOOK_MS=400', '-DFETCH_WORTH_S=3']


# What runs on the phone, built for this computer or for a processor of the phone's kind, by an emulator then.
CC, RUN = os.environ.get('MEGLER_TEST_CC', 'gcc'), os.environ.get('MEGLER_TEST_RUN', '').split()


def run(*cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace', **kw)
    return r.returncode, r.stdout


def library(name, sources, *flags, phone=True):
    """The sources built once into lib<name>.a, eight at a time."""
    cc = CC if phone else 'gcc'
    if cc != 'gcc': name += '-' + os.path.basename(cc)
    lib, o = os.path.join(WORK, 'lib%s.a' % name), os.path.join(WORK, 'o-' + name)
    if not os.path.exists(lib):
        os.makedirs(o, exist_ok=True)
        ps = [subprocess.Popen([cc, '-O2', '-w', '-c', *flags] + p, cwd=o) for p in (sources[i::8] for i in range(8)) if p]
        if any(p.wait() for p in ps): sys.exit(name + ' did not build')
        run('ar', 'cr', lib, *glob.glob(o + '/*.o'))
    return lib


def bearssl(): return library('bearssl', glob.glob(BEAR + '/src/**/*.c', recursive=True), '-I' + BEAR + '/inc', '-I' + BEAR + '/src')


def zlib(phone=True):
    return library('z', [os.path.join(ZLIB, n + '.c') for n in 'adler32 compress crc32 deflate inffast inflate inftrees trees zutil'.split()], '-DHAVE_UNISTD_H', phone=phone)


def program(name, *args, checked=True, phone=True):
    exe, cc = os.path.join(WORK, name), CC if phone else 'gcc'
    code, said = run(cc, '-g', *(['-O1', '-fsanitize=' + os.environ.get('MEGLER_TEST_CHECKS', 'address,undefined')] if checked and not (phone and RUN) else ['-O2']), '-Wall', '-Wextra', '-D_GNU_SOURCE', *args, '-lpthread', '-o', exe)
    print('%s: %s%s' % (name, 'did not build' if code else 'built', ', with warnings' if 'warning' in said else ''))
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


class Quiet(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, *a): pass


def serve(name, handler):
    """An HTTPS server on this computer; its port."""
    s = Quiet(('127.0.0.1', 0), handler)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(os.path.join(WORK, name + '.crt'), os.path.join(WORK, name + '-server.key'))
    s.socket = ctx.wrap_socket(s.socket, server_side=True)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_port
