/* GP3RT-Configurador.exe: the configurator without choosing the folder.
 *
 * A browser page can't open files next to itself. This small program sits in the game folder,
 * serves the configurator (built in) on 127.0.0.1 and opens it in the default browser; the page
 * then reads gp3rt.ini and gp3rt.log from this folder and saves gp3rt.ini back here through it.
 * Only this computer can reach it (127.0.0.1), and every request needs the random key that is in
 * the address the program opened, so other pages in the browser can't use it.
 * It closes itself about 30 seconds after the page is closed.
 *
 * Builds for Windows (clang + lld-link, no SDK) and for Linux (to test it). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cfg_html.h"   /* generated: g_cfg_html[], g_cfg_html_len (GP3RT-Configurador.html) */

#ifdef _WIN32
typedef unsigned int SOCKET_T;
#define BADSOCK ((SOCKET_T)~0u)
#define WINAPI __stdcall
#define DLLIMP __declspec(dllimport)
typedef struct { unsigned short wVersion, wHighVersion; char szDescription[257], szSystemStatus[129]; unsigned short iMaxSockets, iMaxUdpDg; char *lpVendorInfo; } WSADATA;
struct in_addr_ { unsigned long s_addr; };
struct sockaddr_in_ { short sin_family; unsigned short sin_port; struct in_addr_ sin_addr; char sin_zero[8]; };
typedef struct { unsigned int fd_count; SOCKET_T fd_array[64]; } fd_set_;
struct timeval_ { long tv_sec, tv_usec; };
DLLIMP int WINAPI WSAStartup(unsigned short, WSADATA *);
DLLIMP SOCKET_T WINAPI socket(int, int, int);
DLLIMP int WINAPI bind(SOCKET_T, const void *, int);
DLLIMP int WINAPI listen(SOCKET_T, int);
DLLIMP SOCKET_T WINAPI accept(SOCKET_T, void *, int *);
DLLIMP int WINAPI recv(SOCKET_T, char *, int, int);
DLLIMP int WINAPI send(SOCKET_T, const char *, int, int);
DLLIMP int WINAPI closesocket(SOCKET_T);
DLLIMP int WINAPI select(int, fd_set_ *, fd_set_ *, fd_set_ *, const struct timeval_ *);
DLLIMP int WINAPI setsockopt(SOCKET_T, int, int, const char *, int);
DLLIMP unsigned long WINAPI GetModuleFileNameA(void *, char *, unsigned long);
DLLIMP unsigned long WINAPI GetTickCount(void);
DLLIMP void WINAPI ExitProcess(unsigned int);
DLLIMP int WINAPI MessageBoxA(void *, const char *, const char *, unsigned int);
DLLIMP void *WINAPI ShellExecuteA(void *, const char *, const char *, const char *, const char *, int);
DLLIMP int WINAPI QueryPerformanceCounter(long long *);
DLLIMP unsigned long WINAPI GetCurrentProcessId(void);
__declspec(dllimport) int __cdecl remove(const char *);
DLLIMP long WINAPI CoInitializeEx(void *, unsigned long);
DLLIMP int WINAPI MultiByteToWideChar(unsigned, unsigned long, const char *, int, unsigned short *, int);
DLLIMP int WINAPI WideCharToMultiByte(unsigned, unsigned long, const unsigned short *, int, char *, int, const char *, int *);
__declspec(dllimport) int __cdecl rename(const char *, const char *);
#define closesock closesocket
#define AF_INET_ 2
#define SOCK_STREAM_ 1
static unsigned long now_ms(void) { return GetTickCount(); }
static void say(const char *m) { MessageBoxA(0, m, "GP3RT Configurador", 0x30); }
static void open_url(const char *u) { CoInitializeEx(0, 0x2 | 0x4); ShellExecuteA(0, "open", u, 0, 0, 1); }
static int wait_readable(SOCKET_T s, int ms) { fd_set_ f; f.fd_count = 1; f.fd_array[0] = s; struct timeval_ tv = { ms / 1000, (ms % 1000) * 1000 }; return select(0, &f, 0, 0, &tv); }
static void seed_extra(unsigned *a, unsigned *b) { long long q = 0; QueryPerformanceCounter(&q); *a ^= (unsigned)q ^ (unsigned)(q >> 32); *b ^= GetCurrentProcessId() * 2654435761u; }
#else
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <libgen.h>
typedef int SOCKET_T;
#define BADSOCK (-1)
#define closesock close
#define AF_INET_ AF_INET
#define SOCK_STREAM_ SOCK_STREAM
#define sockaddr_in_ sockaddr_in
static unsigned long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static void say(const char *m) { fprintf(stderr, "%s\n", m); }
static void open_url(const char *u) {
    printf("%s\n", u); fflush(stdout);
    if (!getenv("GP3RT_CFG_NOBROWSER")) { char c[700]; snprintf(c, sizeof c, "xdg-open '%s' >/dev/null 2>&1 &", u); if (system(c)) {} }
}
static int wait_readable(SOCKET_T s, int ms) { fd_set f; FD_ZERO(&f); FD_SET(s, &f); struct timeval tv = { ms / 1000, (ms % 1000) * 1000 }; return select(s + 1, &f, 0, 0, &tv); }
static void seed_extra(unsigned *a, unsigned *b) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); *a ^= (unsigned)t.tv_nsec; *b ^= (unsigned)getpid() * 2654435761u; }
#endif

static char g_dir[600];        /* this program's folder, with a trailing separator */
static char g_dirname[260];    /* its last part, shown on the page */
static char g_key[33];
static unsigned long g_last;   /* last sign of life from the page */
static int g_seen;             /* the page has been opened */

static void make_key(void) {
    unsigned a = (unsigned)now_ms() * 747796405u, b = (unsigned)(size_t)&a;
    seed_extra(&a, &b);
    for (int i = 0; i < 32; i++) { a ^= a << 13; a ^= a >> 17; a ^= a << 5; a += b; b = b * 1103515245u + 12345u; g_key[i] = "0123456789abcdefghijklmnopqrstuv"[(a >> 7) & 31]; }
    g_key[32] = 0;
}

static void find_dir(const char *argv0) {
#ifdef _WIN32
    (void)argv0;
    GetModuleFileNameA(0, g_dir, sizeof g_dir);
#else
    if (getenv("GP3RT_CFG_DIR")) snprintf(g_dir, sizeof g_dir, "%s/x", getenv("GP3RT_CFG_DIR"));
    else if (!realpath("/proc/self/exe", g_dir)) snprintf(g_dir, sizeof g_dir, "%s", argv0);
#endif
    char *s = strrchr(g_dir, '\\'), *s2 = strrchr(g_dir, '/'); if (s2 > s) s = s2;
    if (s) s[1] = 0; else strcpy(g_dir, "./");
    size_t n = strlen(g_dir); char tmp[600]; snprintf(tmp, sizeof tmp, "%s", g_dir); if (n > 1) tmp[n - 1] = 0;
    char *p = strrchr(tmp, '\\'), *p2 = strrchr(tmp, '/'); if (p2 > p) p = p2;
    snprintf(g_dirname, sizeof g_dirname, "%s", p ? p + 1 : tmp);
#ifdef _WIN32
    {   /* the folder name is in the Windows code page; the page wants UTF-8 */
        unsigned short w[260]; char u[260 * 3];
        int k = MultiByteToWideChar(0, 0, g_dirname, -1, w, 260);
        if (k > 0 && WideCharToMultiByte(65001, 0, w, -1, u, sizeof u, 0, 0) > 0) snprintf(g_dirname, sizeof g_dirname, "%s", u);
    }
#endif
}

/* a file of this folder, whole; NULL if missing. Names are fixed here, never taken from the page. */
static char *slurp(const char *name, long *len) {
    char p[800]; snprintf(p, sizeof p, "%s%s", g_dir, name);
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64 * 1024 * 1024) { fclose(f); return NULL; }
    char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
    long r = (long)fread(b, 1, (size_t)n, f); fclose(f); b[r] = 0; *len = r; return b;
}
static int exists(const char *name) { long n; char *b = slurp(name, &n); if (!b) return 0; free(b); return 1; }

/* ---- a growing output buffer ---- */
typedef struct { char *p; size_t n, cap; } buf_t;
static void put(buf_t *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) { size_t c = b->cap ? b->cap * 2 : 65536; while (c < b->n + n + 1) c *= 2; char *q = realloc(b->p, c); if (!q) return; b->p = q; b->cap = c; }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void puts_(buf_t *b, const char *s) { put(b, s, strlen(s)); }
static void put_json_str(buf_t *b, const char *s, long n) {   /* JSON string; the bytes are UTF-8 or Latin-1 text */
    puts_(b, "\"");
    for (long i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i]; char e[8];
        if (c == '"' || c == '\\') { e[0] = '\\'; e[1] = (char)c; put(b, e, 2); }
        else if (c == '\n') puts_(b, "\\n"); else if (c == '\r') puts_(b, "\\r"); else if (c == '\t') puts_(b, "\\t");
        else if (c < 0x20) { snprintf(e, sizeof e, "\\u%04x", c); puts_(b, e); }
        else if (c == '<') puts_(b, "\\u003c");
        else put(b, (const char *)&c, 1);
    }
    puts_(b, "\"");
}

static void reply(SOCKET_T c, int code, const char *type, const char *body, size_t n) {
    char h[400];
    int k = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : "Bad Request", type, (unsigned long)n);
    send(c, h, k, 0);
    for (size_t o = 0; o < n;) { int r = send(c, body + o, (int)(n - o > 65536 ? 65536 : n - o), 0); if (r <= 0) break; o += (size_t)r; }
}
static void reply_s(SOCKET_T c, int code, const char *s) { reply(c, code, "application/json; charset=utf-8", s, strlen(s)); }

/* the page, with what it needs to talk back put in front of its script */
static void serve_page(SOCKET_T c) {
    buf_t b = { 0 };
    const char *h = (const char *)g_cfg_html; size_t n = g_cfg_html_len;
    const char *at = strstr(h, "<script>");
    size_t pre = at ? (size_t)(at - h) : n;
    put(&b, h, pre);
    puts_(&b, "<script>window.GP3RT_LOCAL = { key: ");
    put_json_str(&b, g_key, (long)strlen(g_key));
    puts_(&b, ", dir: ");
    put_json_str(&b, g_dirname, (long)strlen(g_dirname));
    puts_(&b, " };</script>\n");
    put(&b, h + pre, n - pre);
    reply(c, 200, "text/html; charset=utf-8", b.p, b.n);
    free(b.p);
}

static void serve_files(SOCKET_T c) {
    buf_t b = { 0 }; long n; char *s;
    puts_(&b, "{\"dir\":"); put_json_str(&b, g_dirname, (long)strlen(g_dirname));
    puts_(&b, ",\"ini\":"); if ((s = slurp("gp3rt.ini", &n))) { put_json_str(&b, s, n); free(s); } else puts_(&b, "null");
    puts_(&b, ",\"log\":"); if ((s = slurp("gp3rt.log", &n))) { put_json_str(&b, s, n > 2000000 ? 2000000 : n); free(s); } else puts_(&b, "null");
    puts_(&b, ",\"exe\":");
    puts_(&b, exists("gp3.exe") || exists("Gp3.exe") || exists("GP3.EXE") || exists("gp3 2000.exe") || exists("gp3_2000.exe") ? "true" : "false");
    puts_(&b, "}");
    reply(c, 200, "application/json; charset=utf-8", b.p, b.n);
    free(b.p);
}

/* gp3rt.ini from the page: written to a temporary file first, then put in place */
static void save_ini(SOCKET_T c, const char *body, size_t n) {
    if (n > 1024 * 1024) { reply_s(c, 400, "{\"ok\":false}"); return; }
    char p[800], t[800]; snprintf(p, sizeof p, "%sgp3rt.ini", g_dir); snprintf(t, sizeof t, "%sgp3rt.ini.novo", g_dir);
    FILE *f = fopen(t, "wb");
    if (!f) { reply_s(c, 200, "{\"ok\":false,\"why\":\"open\"}"); return; }
    size_t w = fwrite(body, 1, n, f); int bad = fclose(f) != 0 || w != n;
    if (bad) { remove(t); reply_s(c, 200, "{\"ok\":false,\"why\":\"write\"}"); return; }
    remove(p);
    if (rename(t, p) != 0) { reply_s(c, 200, "{\"ok\":false,\"why\":\"rename\"}"); return; }
    reply_s(c, 200, "{\"ok\":true}");
}

static void handle(SOCKET_T c) {
    /* read the request: head, then the body by Content-Length */
    size_t cap = 65536, n = 0; char *r = malloc(cap + 1); if (!r) return;
    char *body = NULL; size_t want = 0;
    unsigned long t0 = now_ms();
    for (;;) {
        if (wait_readable(c, 2000) <= 0 || now_ms() - t0 > 10000) break;
        if (n == cap) { if (cap >= 2 * 1024 * 1024) break; char *q = realloc(r, cap * 2 + 1); if (!q) break; r = q; cap *= 2; }
        int k = recv(c, r + n, (int)(cap - n), 0); if (k <= 0) break; n += (size_t)k; r[n] = 0;
        if (!body) {
            char *e = strstr(r, "\r\n\r\n");
            if (e) {
                body = e + 4;
                char *cl = strstr(r, "\r\nContent-Length:"); if (!cl) cl = strstr(r, "\r\ncontent-length:");
                want = cl && cl < e ? (size_t)strtoul(cl + 17, NULL, 10) : 0;
                if (want > 2 * 1024 * 1024) { reply_s(c, 400, "{}"); free(r); return; }
            }
        }
        if (body && (size_t)(r + n - body) >= want) break;
    }
    if (!body) { free(r); return; }
    char meth[8] = "", path[400] = "";
    if (sscanf(r, "%7s %399s", meth, path) != 2) { free(r); return; }
    char *q = strchr(path, '?'); char key[64] = "";
    if (q) { *q++ = 0; char *k = strstr(q, "k="); if (k) { snprintf(key, sizeof key, "%s", k + 2); char *amp = strchr(key, '&'); if (amp) *amp = 0; } }
    int okkey = !strcmp(key, g_key);
    if (!okkey) {
        reply(c, 403, "text/plain; charset=utf-8", "Use the GP3RT-Configurador.exe address.\n", 41);
    } else if (!strcmp(meth, "GET") && (!strcmp(path, "/") || !strcmp(path, "/index.html"))) {
        g_seen = 1; g_last = now_ms(); serve_page(c);
    } else if (!strcmp(meth, "GET") && !strcmp(path, "/api/files")) {
        g_last = now_ms(); serve_files(c);
    } else if (!strcmp(meth, "GET") && !strcmp(path, "/api/ping")) {
        g_last = now_ms(); reply_s(c, 200, "{\"ok\":true}");
    } else if (!strcmp(meth, "POST") && !strcmp(path, "/api/bye")) {
        g_last = now_ms() - 25000; reply_s(c, 200, "{\"ok\":true}");
    } else if (!strcmp(meth, "POST") && !strcmp(path, "/api/ini")) {
        /* only from our own page: a form on another site can't add this header */
        if (!strstr(r, "\r\nX-GP3RT: 1\r\n") && !strstr(r, "\r\nx-gp3rt: 1\r\n")) reply(c, 403, "text/plain", "no\n", 3);
        else { g_last = now_ms(); size_t bl = (size_t)(r + n - body); save_ini(c, body, bl < want ? bl : want); }
    } else reply(c, 404, "text/plain", "not found\n", 10);
    free(r);
}

static int run(const char *argv0) {
    find_dir(argv0);
    make_key();
#ifdef _WIN32
    WSADATA w; if (WSAStartup(0x0202, &w)) { say("Não foi possível iniciar a rede local do Windows."); return 1; }
#endif
    SOCKET_T s = socket(AF_INET_, SOCK_STREAM_, 0);
    if (s == BADSOCK) { say("Não foi possível abrir o configurador (socket)."); return 1; }
    struct sockaddr_in_ a; int port = 0;
    for (int p = 38533; p < 38563; p++) {   /* a fixed port keeps the page's memory (language, tab) between runs */
        memset(&a, 0, sizeof a); a.sin_family = AF_INET_; a.sin_port = (unsigned short)((p >> 8) | ((p & 255) << 8));
#ifdef _WIN32
        a.sin_addr.s_addr = 0x0100007fUL;
#else
        a.sin_addr.s_addr = htonl(0x7f000001);
#endif
        if (bind(s, (void *)&a, sizeof a) == 0) { port = p; break; }
    }
    if (!port || listen(s, 16) != 0) { say("Não foi possível abrir o configurador (porta local ocupada)."); return 1; }
    char url[200]; snprintf(url, sizeof url, "http://127.0.0.1:%d/?k=%s", port, g_key);
    open_url(url);
    g_last = now_ms();
    for (;;) {
        int r = wait_readable(s, 1000);
        unsigned long idle = now_ms() - g_last;
        if (r <= 0) {
            /* the page pings every 5 s: closes 30 s after it goes away, or after 10 minutes if it never opened */
            if ((g_seen && idle > 30000) || (!g_seen && idle > 600000)) break;
            continue;
        }
        SOCKET_T c = accept(s, 0, 0);
        if (c == BADSOCK) continue;
        handle(c);
        closesock(c);
    }
    closesock(s);
    return 0;
}

#ifdef _WIN32
void start(void) { ExitProcess((unsigned)run("")); }
#else
int main(int argc, char **argv) { (void)argc; return run(argv[0]); }
#endif
