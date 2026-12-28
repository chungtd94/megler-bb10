/*
 * Megler on BlackBerry 10: an HTTPS GET into a file, what the library asks GitHub with and downloads its own update by (megler-player --tool
 * fetch). BB10's Qt 4 could not shake hands with GitHub ("SSL handshake failed", seen on the Leap 2026-12-16), nor can its OpenSSL
 * 1.0.1i, which offers TLS 1.0 alone (GitHub: "tlsv1 alert protocol version", seen 2026-12-19): BearSSL does it where the player is built
 * with it (MG_HAVE_BEARSSL), TLS 1.2 with the server's name (SNI); the OpenSSL way stays for a build without it. Certificates are checked
 * against the Android root's authorities (Mozilla's, laid out as Android has them: etc/security/cacerts, every file read, not looked up by
 * hash). HTTP/1.1, so that the end of an answer is known where its length is not (pieces); redirects followed.
 *
 * Megler's BAR is 190 MB: a connection that ends before all of it has come -- the phone's Wi-Fi sleeps, or nothing came for three quarters
 * of a minute -- is made again and goes on from where it was, for as long as something comes. And a slow one is left for another: of
 * GitHub's, one gave a phone 0.3 MB a second and the next, a minute later, 2.8, on the PC beside it 0.3 and 6.5 (2026-12-28).
 * Tried on a PC by tools/test-fetch.py.
 */
#include "fetch.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#if MG_HAVE_BEARSSL
#include <bearssl.h>
#else
#include <openssl/err.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#endif

void player_log(const char *fmt, ...);

#define AUTHORITIES "/accounts/1000/shared/misc/megler/android/etc/security/cacerts"
#ifndef FETCH_WAITS_S
#define FETCH_WAITS_S 45           /* how long the server may say nothing */
#endif
#ifndef FETCH_PAUSE_MS
#define FETCH_PAUSE_MS 2000        /* before a connection that was cut is made again; longer each time nothing came of it */
#endif
#define FETCH_FRUITLESS 6          /* so many in a row that brought nothing are enough */
#ifndef FETCH_LOOK_MS
#define FETCH_LOOK_MS 5000         /* a connection is looked at after so long: */
#endif
#define FETCH_SLOW (700 << 10)     /* one that brings less than this a second is left for another, */
#ifndef FETCH_WORTH_S
#define FETCH_WORTH_S 30           /* where the rest would take it longer than this, */
#endif
#define FETCH_LOOKS 8              /* so many times, and then the network is taken for as slow as that */

/* A connection, within twenty seconds an address, on which neither side is waited for for ever. */
static int tcp_connect(const char *host, const char *port, int turn)
{
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1, count = 0, i;
    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0) return -1;
    for (ai = res; ai; ai = ai->ai_next) count++;
    /* (Another of its addresses each turn.) */
    for (i = 0; i < count; i++) {
        int k = (turn + i) % count;
        struct timeval tv = { 20, 0 };
        int flags, bad = 0;
        socklen_t n = sizeof(bad);
        fd_set w;
        for (ai = res; k > 0; k--) ai = ai->ai_next;
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        flags = fcntl(fd, F_GETFL);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        FD_ZERO(&w);
        FD_SET(fd, &w);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0 ||
            (errno == EINPROGRESS && select(fd + 1, NULL, &w, NULL, &tv) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, (void *)&bad, &n) == 0 && bad == 0)) {
            tv.tv_sec = FETCH_WAITS_S;
            tv.tv_usec = 0;
            fcntl(fd, F_SETFL, flags);
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (void *)&tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (void *)&tv, sizeof(tv));
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

#if MG_HAVE_BEARSSL
/* ------------------------------------------------------------------------------------------------------- TLS by BearSSL */

/* The authorities, PEM, each decoded into a trust anchor, once (tools/build-bearssl-qnx.sh). */
typedef struct anchors {
    br_x509_trust_anchor *ta;
    size_t n, cap;
} anchors;

typedef struct bytes {
    unsigned char *p;
    size_t n, cap;
} bytes;

static void bytes_add(void *ctx, const void *data, size_t len)
{
    bytes *b = (bytes *)ctx;
    if (b->n + len > b->cap) {
        size_t cap = (b->n + len) * 2 + 256;
        unsigned char *p = (unsigned char *)realloc(b->p, cap);
        if (!p) return;
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, data, len);
    b->n += len;
}

static void *dup_of(const void *p, size_t n)
{
    void *q = malloc(n ? n : 1);
    if (q && n) memcpy(q, p, n);
    return q;
}

/* One certificate (DER) made a trust anchor: its name and its key. */
static void anchor_add(anchors *a, const unsigned char *der, size_t len)
{
    br_x509_decoder_context dc;
    bytes dn = { NULL, 0, 0 };
    br_x509_pkey *pk;
    br_x509_trust_anchor *t;
    br_x509_decoder_init(&dc, bytes_add, &dn);
    br_x509_decoder_push(&dc, der, len);
    pk = br_x509_decoder_get_pkey(&dc);
    if (!pk || br_x509_decoder_last_error(&dc) != 0) {
        free(dn.p);
        return;
    }
    if (a->n == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 160;
        br_x509_trust_anchor *ta = (br_x509_trust_anchor *)realloc(a->ta, cap * sizeof(*ta));
        if (!ta) { free(dn.p); return; }
        a->ta = ta;
        a->cap = cap;
    }
    t = &a->ta[a->n];
    memset(t, 0, sizeof(*t));
    t->dn.data = dn.p;
    t->dn.len = dn.n;
    t->flags = br_x509_decoder_isCA(&dc) ? BR_X509_TA_CA : 0;
    t->pkey.key_type = pk->key_type;
    if (pk->key_type == BR_KEYTYPE_RSA) {
        t->pkey.key.rsa.n = (unsigned char *)dup_of(pk->key.rsa.n, pk->key.rsa.nlen);
        t->pkey.key.rsa.nlen = pk->key.rsa.nlen;
        t->pkey.key.rsa.e = (unsigned char *)dup_of(pk->key.rsa.e, pk->key.rsa.elen);
        t->pkey.key.rsa.elen = pk->key.rsa.elen;
    } else if (pk->key_type == BR_KEYTYPE_EC) {
        t->pkey.key.ec.curve = pk->key.ec.curve;
        t->pkey.key.ec.q = (unsigned char *)dup_of(pk->key.ec.q, pk->key.ec.qlen);
        t->pkey.key.ec.qlen = pk->key.ec.qlen;
    } else {
        free(dn.p);
        return;
    }
    a->n++;
}

/* The CERTIFICATE objects of a PEM file. */
static void anchors_of_pem(anchors *a, const unsigned char *data, size_t len)
{
    br_pem_decoder_context pc;
    bytes der = { NULL, 0, 0 };
    int in_cert = 0;
    br_pem_decoder_init(&pc);
    while (len > 0) {
        size_t used = br_pem_decoder_push(&pc, data, len);
        data += used;
        len -= used;
        switch (br_pem_decoder_event(&pc)) {
        case BR_PEM_BEGIN_OBJ:
            in_cert = !strcmp(br_pem_decoder_name(&pc), "CERTIFICATE") || !strcmp(br_pem_decoder_name(&pc), "X509 CERTIFICATE");
            der.n = 0;
            br_pem_decoder_setdest(&pc, in_cert ? bytes_add : NULL, in_cert ? &der : NULL);
            break;
        case BR_PEM_END_OBJ:
            if (in_cert && der.n) anchor_add(a, der.p, der.n);
            in_cert = 0;
            break;
        case BR_PEM_ERROR:
            free(der.p);
            return;
        default:
            break;
        }
    }
    free(der.p);
}

static uint8_t *file_whole(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *p = NULL;
    long size;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 && (p = (uint8_t *)malloc((size_t)size))) *n = fread(p, 1, (size_t)size, f);
    fclose(f);
    return p;
}

static anchors g_anchors;
static void load_anchors(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) return;
    while ((e = readdir(d))) {
        char p[600];
        size_t n = 0;
        uint8_t *data;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        data = file_whole(p, &n);
        if (data) anchors_of_pem(&g_anchors, data, n);
        free(data);
    }
    closedir(d);
    player_log("fetch: %d certificate authorities from %s", (int)g_anchors.n, dir);
}

static int sock_read(void *ctx, unsigned char *buf, size_t len)
{
    for (;;) {
        ssize_t r = read(*(int *)ctx, buf, len);
        if (r < 0 && errno == EINTR) continue;
        return r <= 0 ? -1 : (int)r;
    }
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len)
{
    for (;;) {
        ssize_t r = write(*(int *)ctx, buf, len);
        if (r < 0 && errno == EINTR) continue;
        return r <= 0 ? -1 : (int)r;
    }
}

typedef struct tls_conn {
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    br_sslio_context io;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
    int fd;
} tls_conn;

static tls_conn *tls_open(const char *host, int fd)
{
    tls_conn *c = (tls_conn *)calloc(1, sizeof(tls_conn));
    if (!c) return NULL;
    c->fd = fd;
    br_ssl_client_init_full(&c->sc, &c->xc, g_anchors.ta, g_anchors.n);
    br_ssl_engine_set_buffer(&c->sc.eng, c->iobuf, sizeof(c->iobuf), 1);
    br_ssl_client_reset(&c->sc, host, 0);
    br_sslio_init(&c->io, &c->sc.eng, sock_read, &c->fd, sock_write, &c->fd);
    return c;
}
static int tls_write(tls_conn *c, const void *p, size_t n)
{
    if (br_sslio_write_all(&c->io, p, n) != 0 || br_sslio_flush(&c->io) != 0) return -1;
    return (int)n;
}
static int tls_read(tls_conn *c, void *p, size_t n) { return br_sslio_read(&c->io, p, n); }
static int tls_error(tls_conn *c) { return br_ssl_engine_last_error(&c->sc.eng); }
static bool tls_ended(tls_conn *c) { return br_ssl_engine_current_state(&c->sc.eng) == BR_SSL_CLOSED && tls_error(c) == BR_ERR_OK; }
static void tls_close(tls_conn *c)
{
    if (!c) return;
    close(c->fd);
    free(c);
}
static void tls_why(tls_conn *c, char *out, size_t cap) { snprintf(out, cap, "BearSSL error %d", tls_error(c)); }

typedef br_sha256_context sum_t;
static void sum_begin(sum_t *s) { br_sha256_init(s); }
static void sum_add(sum_t *s, const void *p, size_t n) { br_sha256_update(s, p, n); }
static void sum_end(sum_t *s, unsigned char out[32]) { br_sha256_out(s, out); }
#else
/* ------------------------------------------------------------------------------------------- by the phone's own OpenSSL */

static void load_authorities(SSL_CTX *ctx, const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    X509_STORE *store = SSL_CTX_get_cert_store(ctx);
    int n = 0;
    if (!d) return;
    while ((e = readdir(d))) {
        char p[600];
        FILE *f;
        X509 *x;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        f = fopen(p, "r");
        if (!f) continue;
        while ((x = PEM_read_X509(f, NULL, NULL, NULL))) {
            if (X509_STORE_add_cert(store, x)) n++;
            X509_free(x);
        }
        ERR_clear_error();
        fclose(f);
    }
    closedir(d);
    player_log("fetch: %d certificate authorities from %s", n, dir);
}

static SSL_CTX *g_ctx;
static void load_anchors(const char *dir)
{
    if (g_ctx) return;
    SSL_library_init();
    SSL_load_error_strings();
    g_ctx = SSL_CTX_new(SSLv23_client_method());
    SSL_CTX_set_options(g_ctx, SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3);
    SSL_CTX_set_cipher_list(g_ctx, "ECDHE+AESGCM:ECDHE+AES:DHE+AESGCM:AES:!aNULL:!eNULL:!MD5:!RC4");
    load_authorities(g_ctx, dir);
    SSL_CTX_set_verify(g_ctx, SSL_VERIFY_PEER, NULL);
}

typedef struct tls_conn {
    SSL *ssl;
    int fd;
    bool up;
} tls_conn;

static tls_conn *tls_open(const char *host, int fd)
{
    tls_conn *c = (tls_conn *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->fd = fd;
    c->ssl = SSL_new(g_ctx);
    SSL_set_fd(c->ssl, fd);
    SSL_set_tlsext_host_name(c->ssl, host);
    c->up = SSL_connect(c->ssl) == 1;
    return c;
}
static int tls_write(tls_conn *c, const void *p, size_t n) { return c->up && SSL_write(c->ssl, p, (int)n) == (int)n ? (int)n : -1; }
static int tls_read(tls_conn *c, void *p, size_t n) { return SSL_read(c->ssl, p, (int)n); }
static bool tls_ended(tls_conn *c) { return (SSL_get_shutdown(c->ssl) & SSL_RECEIVED_SHUTDOWN) != 0; }
static void tls_why(tls_conn *c, char *out, size_t cap)
{
    char e[160];
    ERR_error_string_n(ERR_get_error(), e, sizeof(e));
    snprintf(out, cap, "%s (verify %ld)", e, SSL_get_verify_result(c->ssl));
}
static void tls_close(tls_conn *c)
{
    if (!c) return;
    SSL_free(c->ssl);
    close(c->fd);
    free(c);
}

typedef SHA256_CTX sum_t;
static void sum_begin(sum_t *s) { SHA256_Init(s); }
static void sum_add(sum_t *s, const void *p, size_t n) { SHA256_Update(s, p, n); }
static void sum_end(sum_t *s, unsigned char out[32]) { SHA256_Final(out, s); }
#endif

/* ----------------------------------------------------------------------------------------------------------------- the file */

/* A header's value: its name in any case, as servers write them; "" where the head has none. */
static bool head_value(const char *head, const char *name, char *out, size_t cap)
{
    const char *l = strstr(head, "\r\n");
    const size_t len = strlen(name);
    out[0] = 0;
    while (l && l[2] && l[2] != '\r') {
        const char *end = strstr(l + 2, "\r\n");
        l += 2;
        if (!strncasecmp(l, name, len) && l[len] == ':') {
            const char *v = l + len + 1;
            size_t n;
            while (*v == ' ' || *v == '\t') v++;
            n = end ? (size_t)(end - v) : strlen(v);
            snprintf(out, cap, "%.*s", (int)n, v);
            return true;
        }
        l = end;
    }
    return false;
}

typedef struct target {
    FILE *f;
    long long has;                 /* what of it has come */
    sum_t sum;
    bool full;                     /* it could not be written */
    int slow;                      /* so many connections were left for others */
} target;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void target_add(target *t, const void *p, size_t n)
{
    if (!n || t->full) return;
    if (fwrite(p, 1, n, t->f) != n) {
        t->full = true;
        return;
    }
    sum_add(&t->sum, p, n);
    t->has += (long long)n;
}

/* From the beginning again: the server does not go on from where it was. */
static bool target_anew(target *t)
{
    if (fflush(t->f) != 0 || ftruncate(fileno(t->f), 0) != 0 || fseek(t->f, 0, SEEK_SET) != 0) return false;
    t->has = 0;
    sum_begin(&t->sum);
    return true;
}

/*
 * An answer in pieces (HTTP/1.1's chunked coding): each behind a line with its length in hexadecimal, and one of length 0 at the end.
 * GitHub's API answers so where it has not got the answer ready. Asked in HTTP/1.0, which knows no pieces, it gave no length either and closed
 * the connection before the end one time in three (8927 bytes of 39118, 2026-12-28), as politely as after all of it: the library read half a
 * list of releases, and said that GitHub has no Megler.
 */
typedef struct pieces {
    enum { PIECE_LENGTH, PIECE_LINE, PIECE_BODY, PIECE_BEHIND } at;
    int digits;
    long long left;
    bool done, bad;
} pieces;

static void pieces_add(pieces *k, target *t, const char *p, size_t n)
{
    while (n && !k->done && !k->bad) {
        int c;
        if (k->at == PIECE_BODY) {
            const size_t some = (long long)n < k->left ? n : (size_t)k->left;
            target_add(t, p, some);
            p += some;
            n -= some;
            if (!(k->left -= (long long)some)) k->at = PIECE_BEHIND;
            continue;
        }
        c = (unsigned char)*p++;
        n--;
        if (k->at == PIECE_BEHIND) {
            if (c == '\n') {
                k->at = PIECE_LENGTH;
                k->digits = 0;
            } else if (c != '\r') k->bad = true;
        } else if (c == '\n') {
            if (!k->digits) k->bad = true;
            else if (!k->left) k->done = true;
            else k->at = PIECE_BODY;
        } else if (k->at == PIECE_LENGTH && isxdigit(c)) {
            k->left = k->left * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
            if (++k->digits > 12) k->bad = true;
        } else if (k->at == PIECE_LENGTH) {      /* the line's end, or an extension's words, which say nothing to us */
            if (c == '\r' || c == ';' || c == ' ' || c == '\t') k->at = PIECE_LINE;
            else k->bad = true;
        }
    }
}

/*
 * One connection's worth: 0 all of it is there, 1 it will not come (said in `why`), 2 it was cut short or did not come about, 3 another
 * address is to be asked (left in `url`), 4 it was slow, and another may not be.
 */
static int fetch_once(char *url, size_t url_cap, target *t, char *why, size_t why_cap)
{
    char name[512], host[512], port[16] = "443", path[1536], req[2600], head[16384], v[1700], tls[200];
    const char *p = url, *slash;
    char *body, *colon;
    long long whole = -1, had, began;
    bool looked, in_pieces;
    int fd, status = 0, n, got = 0;
    pieces k;
    tls_conn *c;
    if (strncmp(p, "https://", 8)) {
        snprintf(why, why_cap, "not https: %.200s", url);
        return 1;
    }
    p += 8;
    slash = strchr(p, '/');
    snprintf(name, sizeof(name), "%.*s", slash ? (int)(slash - p) : (int)strlen(p), p);
    snprintf(path, sizeof(path), "%s", slash ? slash : "/");
    snprintf(host, sizeof(host), "%s", name);
    if ((colon = strrchr(host, ':')) != NULL) {
        snprintf(port, sizeof(port), "%s", colon + 1);
        *colon = 0;
    }
    if ((fd = tcp_connect(host, port, t->slow)) < 0) {
        snprintf(why, why_cap, "no connection to %.200s", host);
        return 2;
    }
    if (!(c = tls_open(host, fd))) {
        close(fd);
        snprintf(why, why_cap, "no memory");
        return 1;
    }
    n = snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Megler-BB10\r\nAccept: */*\r\n", path, name);
    if (t->has > 0) n += snprintf(req + n, sizeof(req) - (size_t)n, "Range: bytes=%lld-\r\n", t->has);
    snprintf(req + n, sizeof(req) - (size_t)n, "Connection: close\r\n\r\n");
    if (tls_write(c, req, strlen(req)) < 0) {
        tls_why(c, tls, sizeof(tls));
        snprintf(why, why_cap, "TLS with %.200s failed: %s", host, tls);
        tls_close(c);
        return 2;
    }
    while (got < (int)sizeof(head) - 1 && (n = tls_read(c, head + got, sizeof(head) - 1 - (size_t)got)) > 0) {
        got += n;
        head[got] = 0;
        if (strstr(head, "\r\n\r\n")) break;
    }
    head[got] = 0;
    body = strstr(head, "\r\n\r\n");
    if (!body) {
        tls_why(c, tls, sizeof(tls));
        if (got) snprintf(why, why_cap, "%.200s answered in no known way", host);
        else snprintf(why, why_cap, "%.200s did not answer: %s", host, tls);
        tls_close(c);
        return 2;
    }
    body += 4;
    sscanf(head, "HTTP/%*s %d", &status);
    if (status >= 300 && status < 400 && head_value(head, "location", v, sizeof(v)) && v[0]) {
        if (v[0] == '/') snprintf(url, url_cap, "https://%s%s", name, v);
        else snprintf(url, url_cap, "%s", v);
        tls_close(c);
        return 3;
    }
    if (status < 200 || status >= 300) {
        /* (A server's own trouble may pass.) */
        snprintf(why, why_cap, "%.200s answered %d", host, status);
        tls_close(c);
        return status >= 500 ? 2 : 1;
    }
    if (t->has > 0) {
        long long from = -1;
        if (status == 206 && head_value(head, "content-range", v, sizeof(v))) sscanf(v, "bytes %lld-", &from);
        if (from != t->has && !target_anew(t)) t->full = true;
    }
    memset(&k, 0, sizeof(k));
    in_pieces = head_value(head, "transfer-encoding", v, sizeof(v)) && !strcasecmp(v, "chunked");
    if (!in_pieces && head_value(head, "content-length", v, sizeof(v)) && isdigit((unsigned char)v[0])) whole = t->has + strtoll(v, NULL, 10);
    /* (Left only where the server goes on from any place, as it says.) */
    looked = t->slow >= FETCH_LOOKS || whole < 0 || !(status == 206 || (head_value(head, "accept-ranges", v, sizeof(v)) && !strcasecmp(v, "bytes")));
    had = t->has;
    began = now_ms();
    n = (int)(head + got - body);
    if (in_pieces) pieces_add(&k, t, body, (size_t)n);
    else target_add(t, body, (size_t)n);
    while (!t->full && (in_pieces ? !k.done && !k.bad : whole < 0 || t->has < whole)) {
        char buf[32768];
        n = tls_read(c, buf, sizeof(buf));
        if (n <= 0) break;
        if (in_pieces) pieces_add(&k, t, buf, (size_t)n);
        else target_add(t, buf, (size_t)n);
        if (!looked && now_ms() - began >= FETCH_LOOK_MS) {
            const long long rate = (t->has - had) * 1000 / (now_ms() - began);
            looked = true;
            if (!t->full && rate < FETCH_SLOW && whole - t->has > rate * FETCH_WORTH_S) {
                snprintf(why, why_cap, "%lld KB a second from this connection", rate >> 10);
                t->slow++;
                tls_close(c);
                return 4;
            }
        }
    }
    /* (No length and no pieces: all of it is there if the server said that it was the end, not where the connection just broke off.) */
    in_pieces = in_pieces ? !k.done : whole < 0 && !tls_ended(c);
    tls_close(c);
    if (t->full) {
        snprintf(why, why_cap, "the phone has no room for it (%lld MB came)", t->has >> 20);
        return 1;
    }
    if (k.bad) {
        snprintf(why, why_cap, "%.200s answered in no known way", host);
        return 1;
    }
    if (in_pieces) {
        snprintf(why, why_cap, "%lld bytes came, and not the end of it", t->has);
        return 2;
    }
    if (whole >= 0 && t->has < whole) {
        snprintf(why, why_cap, "%lld of %lld bytes came, and no more", t->has, whole);
        return 2;
    }
    return 0;
}

int player_fetch(const char *url, const char *out, const char *sum, const char *authorities)
{
    char cur[2048], why[400] = "";
    long long last = 0;
    int hops = 0, fruitless = 0, cuts = 0, r;
    target t;
    signal(SIGPIPE, SIG_IGN);
    load_anchors(authorities ? authorities : AUTHORITIES);
    memset(&t, 0, sizeof(t));
    if (!(t.f = fopen(out, "wb"))) {
        printf("fetch: cannot write %s\n", out);
        return 1;
    }
    setvbuf(t.f, NULL, _IOFBF, 256 << 10);
    sum_begin(&t.sum);
    snprintf(cur, sizeof(cur), "%s", url);
    for (;;) {
        r = fetch_once(cur, sizeof(cur), &t, why, sizeof(why));
        if (r == 0) break;
        /* (An address that was good for some minutes only and is not any more: the first one leads to another.) */
        if (r == 1 && t.has > 0 && !t.full && strcmp(cur, url)) r = 2;
        if (r == 3 && ++hops <= 8) continue;
        if (r == 4) {
            player_log("fetch: %s: another is tried, on from %lld bytes", why, t.has);
            continue;
        }
        if (r == 3) snprintf(why, sizeof(why), "too many redirects");
        /*
         * Cut short: from the first address again, as the one it led to is good for some minutes only. Not where nothing of it has come
         * yet and the first try failed: whoever asks is told at once that there is no network.
         */
        if (r == 2 && t.has > 0 && (fruitless = t.has > last ? 0 : fruitless + 1) < FETCH_FRUITLESS) {
            last = t.has;
            cuts++;
            player_log("fetch: %s: on from %lld bytes", why, t.has);
            usleep((useconds_t)FETCH_PAUSE_MS * 1000 * (useconds_t)(fruitless + 1));
            snprintf(cur, sizeof(cur), "%s", url);
            hops = 0;
            continue;
        }
        printf("fetch: %s\n", why);
        fclose(t.f);
        return 1;
    }
    if (fclose(t.f) != 0) {
        printf("fetch: the phone has no room for it (%lld MB came)\n", t.has >> 20);
        return 1;
    }
    if (sum) {
        unsigned char is[32];
        char text[65];
        int i;
        sum_end(&t.sum, is);
        for (i = 0; i < 32; i++) snprintf(text + i * 2, 3, "%02x", is[i]);
        if (strcasecmp(text, sum)) {
            printf("fetch: its SHA-256 is %.12s..., not %.12s...\n", text, sum);
            return 1;
        }
    }
    printf("fetch: %lld bytes%s", t.has, sum ? ", the SHA-256 as it should be" : "");
    if (cuts + t.slow) printf(", in %d pieces", cuts + t.slow + 1);
    printf(": %s\n", cur);
    return 0;
}
