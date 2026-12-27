/*
 * Native Windows (Winsock2 + BCrypt + Win32) host capability shim for running
 * clever-discord examples compiled with `clever c <example>.clvr --caps=host`.
 *
 * Targets CleverLang 0.4.3's `--caps=host` ABI where `main(io: Io): U8` is
 * exported as `uint8_t clever_main(uint8_t *v0_io)`.
 *
 * Build example (PowerShell / Nushell):
 *   clever c examples/ping_bot.clvr --caps=host -o ping_bot.c
 *   clang -std=c11 -O2 ping_bot.c examples/windows/win_host.c -lws2_32 -lbcrypt -o ping_bot.exe
 */

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t clever_main(uint8_t *v0_io);

static const uint64_t CLV_FS_FAIL = UINT64_MAX;
static const uint64_t CLV_NET_AGAIN = UINT64_MAX - 1ULL;

/* ---- CLI arguments & environment ---------------------------------------- */

static int g_argc = 0;
static char **g_argv = NULL;

uint64_t ioArgCount(void) {
  return g_argc > 1 ? (uint64_t)(g_argc - 1) : 0;
}

uint64_t ioCpuCount(void) {
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  return si.dwNumberOfProcessors > 0 ? (uint64_t)si.dwNumberOfProcessors : 1;
}

uint64_t ioArgLen(uint64_t idx) {
  if (idx + 1 >= (uint64_t)g_argc || !g_argv[idx + 1]) return CLV_FS_FAIL;
  return (uint64_t)strlen(g_argv[idx + 1]);
}

uint64_t ioArgByte(uint64_t idx, uint64_t pos) {
  if (idx + 1 >= (uint64_t)g_argc || !g_argv[idx + 1]) return 0;
  const char *s = g_argv[idx + 1];
  size_t len = strlen(s);
  return pos < len ? (uint64_t)(uint8_t)s[pos] : 0;
}

static const char *lookup_env_slice(const uint8_t *name, uint64_t name_len) {
  if (!name || name_len == 0 || name_len >= 256) return NULL;
  char key[256];
  memcpy(key, name, (size_t)name_len);
  key[name_len] = '\0';
  return getenv(key);
}

uint64_t ioEnvLen(uint8_t *name, uint64_t name_len) {
  const char *val = lookup_env_slice(name, name_len);
  if (!val) return CLV_FS_FAIL;
  return (uint64_t)strlen(val);
}

uint64_t ioEnvByte(uint8_t *name, uint64_t name_len, uint64_t idx) {
  const char *val = lookup_env_slice(name, name_len);
  if (!val) return 0;
  size_t len = strlen(val);
  return idx < len ? (uint64_t)(uint8_t)val[idx] : 0;
}

/* ---- Standard output / stderr ------------------------------------------- */

static FILE *stream_for_out(const uint8_t *a0) {
  uint64_t stream = 1;
  if (a0) memcpy(&stream, a0, sizeof(stream));
  return (stream == 2) ? stderr : stdout;
}

void clever_io_write(uint8_t *a0, uint8_t *a1, uint64_t a2) {
  FILE *f = stream_for_out(a0);
  if (a1 && a2 > 0) fwrite(a1, 1, (size_t)a2, f);
  fflush(f);
}

void clever_io_println(uint8_t *a0, uint8_t *a1, uint64_t a2) {
  FILE *f = stream_for_out(a0);
  if (a1 && a2 > 0) fwrite(a1, 1, (size_t)a2, f);
  fputc('\n', f);
  fflush(f);
}

void clever_io_print_u64(uint8_t *a0, uint64_t x) {
  FILE *f = stream_for_out(a0);
  fprintf(f, "%llu", (unsigned long long)x);
  fflush(f);
}

uint64_t clever_io_out_error(uint8_t *a0) {
  (void)a0;
  return 0;
}

/* ---- Clocks & CSPRNG ---------------------------------------------------- */

uint64_t clever_io_clock_now(uint8_t *a0) {
  (void)a0;
  static LARGE_INTEGER freq = {0};
  if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER cnt;
  QueryPerformanceCounter(&cnt);
  return (uint64_t)((double)cnt.QuadPart * 1e9 / (double)freq.QuadPart);
}

uint64_t clever_io_wall_now(uint8_t *a0) {
  (void)a0;
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  /* 100ns ticks since 1601-01-01 -> ns since 1970-01-01 */
  const uint64_t EPOCH_DIFF = 116444736000000000ULL;
  if (u.QuadPart < EPOCH_DIFF) return 0;
  return (u.QuadPart - EPOCH_DIFF) * 100ULL;
}

uint64_t clever_io_clock_deadline(uint8_t *a0, uint64_t target_ns) {
  uint64_t now = clever_io_clock_now(a0);
  if (target_ns > now) {
    uint64_t rem_ms = (target_ns - now + 999999ULL) / 1000000ULL;
    Sleep((DWORD)(rem_ms > 60000ULL ? 60000ULL : rem_ms));
  }
  return clever_io_clock_now(a0);
}

uint64_t clever_io_random(uint8_t *a0) {
  (void)a0;
  uint64_t v = 0;
  BCryptGenRandom(NULL, (PUCHAR)&v, (ULONG)sizeof(v), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  return v;
}

uint64_t clever_io_random_fill(uint8_t *a0, uint8_t *a1, uint64_t a2) {
  (void)a0;
  if (a1 && a2 > 0) {
    BCryptGenRandom(NULL, (PUCHAR)a1, (ULONG)a2, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  }
  return a2;
}

/* ---- Console Ctrl+C / SIGTERM shutdown trapping ------------------------- */

static volatile LONG g_sig_stopped = 0;

static BOOL WINAPI win_ctrl_handler(DWORD ctrl_type) {
  switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_SHUTDOWN_EVENT:
      InterlockedExchange(&g_sig_stopped, 1);
      return TRUE;
    default:
      return FALSE;
  }
}

uint64_t clever_net_trap_signals(uint8_t *a0) {
  (void)a0;
  InterlockedExchange(&g_sig_stopped, 0);
  return SetConsoleCtrlHandler(win_ctrl_handler, TRUE) ? 0 : CLV_FS_FAIL;
}

uint64_t clever_net_stopped(uint8_t *a0) {
  (void)a0;
  return InterlockedCompareExchange(&g_sig_stopped, 0, 0) ? 1 : 0;
}

/* ---- Winsock2 TCP sockets ----------------------------------------------- */

#define MAX_SOCKS 256
static SOCKET g_socks[MAX_SOCKS];
static int g_sock_used[MAX_SOCKS];

static uint64_t alloc_sock(SOCKET s) {
  for (uint64_t i = 1; i < MAX_SOCKS; i++) {
    if (!g_sock_used[i]) {
      g_sock_used[i] = 1;
      g_socks[i] = s;
      return i;
    }
  }
  return 0;
}

static SOCKET get_sock(uint64_t h) {
  if (h == 0 || h >= MAX_SOCKS || !g_sock_used[h]) return INVALID_SOCKET;
  return g_socks[h];
}

uint64_t clever_net_connect_timeout(
    uint8_t *a0, uint8_t *host, uint64_t host_len, uint64_t port, uint64_t ms) {
  (void)a0;
  if (!host || host_len == 0 || host_len > 255) return 0;
  char hbuf[256];
  memcpy(hbuf, host, (size_t)host_len);
  hbuf[host_len] = '\0';
  char pbuf[16];
  snprintf(pbuf, sizeof(pbuf), "%llu", (unsigned long long)port);

  struct addrinfo hints;
  struct addrinfo *res = NULL;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(hbuf, pbuf, &hints, &res) != 0 || !res) return 0;

  SOCKET s = INVALID_SOCKET;
  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) continue;
    DWORD tv = (DWORD)(ms > 0 ? ms : 15000);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));
    if (connect(s, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
    closesocket(s);
    s = INVALID_SOCKET;
  }
  freeaddrinfo(res);
  if (s == INVALID_SOCKET) return 0;
  uint64_t h = alloc_sock(s);
  if (h == 0) closesocket(s);
  return h;
}

uint64_t clever_net_connect(uint8_t *a0, uint8_t *host, uint64_t host_len, uint64_t port) {
  return clever_net_connect_timeout(a0, host, host_len, port, 15000);
}

uint64_t clever_net_set_nodelay(uint8_t *a0, uint64_t c, uint64_t on) {
  (void)a0;
  SOCKET s = get_sock(c);
  if (s == INVALID_SOCKET) return CLV_FS_FAIL;
  int v = on ? 1 : 0;
  return setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&v, sizeof(v)) == 0
             ? 0
             : CLV_FS_FAIL;
}

uint64_t clever_net_send(uint8_t *a0, uint64_t c, uint8_t *src, uint64_t len) {
  (void)a0;
  SOCKET s = get_sock(c);
  if (s == INVALID_SOCKET) return CLV_FS_FAIL;
  int chunk = len > (uint64_t)INT_MAX ? INT_MAX : (int)len;
  int n = send(s, (const char *)src, chunk, 0);
  if (n < 0) return CLV_FS_FAIL;
  return (uint64_t)n;
}

uint64_t clever_net_recv_timeout(
    uint8_t *a0, uint64_t c, uint8_t *buf, uint64_t len, uint64_t ms) {
  (void)a0;
  SOCKET s = get_sock(c);
  if (s == INVALID_SOCKET) return CLV_FS_FAIL;
  WSAPOLLFD pfd;
  pfd.fd = s;
  pfd.events = POLLRDNORM;
  pfd.revents = 0;
  int pr = WSAPoll(&pfd, 1, (INT)(ms > 60000ULL ? 60000ULL : ms));
  if (pr == 0) return CLV_NET_AGAIN;
  if (pr < 0) return CLV_FS_FAIL;
  int chunk = len > (uint64_t)INT_MAX ? INT_MAX : (int)len;
  int n = recv(s, (char *)buf, chunk, 0);
  if (n < 0) {
    int e = WSAGetLastError();
    if (e == WSAETIMEDOUT || e == WSAEWOULDBLOCK) return CLV_NET_AGAIN;
    return CLV_FS_FAIL;
  }
  return (uint64_t)n;
}

uint64_t clever_net_recv(uint8_t *a0, uint64_t c, uint8_t *buf, uint64_t len) {
  return clever_net_recv_timeout(a0, c, buf, len, 60000);
}

uint64_t clever_net_close(uint8_t *a0, uint64_t c) {
  (void)a0;
  if (c == 0 || c >= MAX_SOCKS || !g_sock_used[c]) return 0;
  closesocket(g_socks[c]);
  g_sock_used[c] = 0;
  g_socks[c] = INVALID_SOCKET;
  return 0;
}

/* Timer-only poller used by backoff waits; wakes early on Ctrl+C. */
uint64_t clever_net_poller(uint8_t *a0) {
  (void)a0;
  return 1;
}

uint64_t clever_net_wait(
    uint8_t *a0, uint64_t p, uint8_t *ev, uint64_t ev_len, uint64_t ms) {
  (void)a0;
  (void)p;
  (void)ev;
  (void)ev_len;
  uint64_t rem = ms > 60000ULL ? 60000ULL : ms;
  while (rem > 0 && !InterlockedCompareExchange(&g_sig_stopped, 0, 0)) {
    DWORD step = (DWORD)(rem > 50ULL ? 50ULL : rem);
    Sleep(step);
    rem -= step;
  }
  return 0;
}

/* ---- Entry point -------------------------------------------------------- */

int main(int argc, char **argv) {
  g_argc = argc;
  g_argv = argv;

  SetConsoleOutputCP(CP_UTF8);

  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    fprintf(stderr, "WSAStartup failed\n");
    return 1;
  }

  /* CleverLang Io capability struct (160 bytes):
   *   offset  0 (24B): Out (stream = 1 -> stdout)
   *   offset 24 (24B): Err (stream = 2 -> stderr)
   */
  uint8_t io[160];
  memset(io, 0, sizeof(io));
  uint64_t s1 = 1;
  uint64_t s2 = 2;
  memcpy(io + 0, &s1, sizeof(s1));
  memcpy(io + 24, &s2, sizeof(s2));

  uint8_t rc = clever_main(io);
  WSACleanup();
  return (int)rc;
}
