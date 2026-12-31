#ifdef _WIN32
#define _CRT_RAND_S
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#elif defined(__EMSCRIPTEN__)
#include "net_websocket.h"
#include <time.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#endif

#include "net_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sim/sim.h"

/* --------------------------------------------- the few platform differences */

#ifdef _WIN32
typedef SOCKET Socket;
#define SOCKET_NONE INVALID_SOCKET
#define SEND_FLAGS  0
static bool would_block(void)          { return WSAGetLastError() == WSAEWOULDBLOCK; }
static bool connecting(void)           { return WSAGetLastError() == WSAEWOULDBLOCK; }
static void close_socket(Socket s)     { closesocket(s); }
static int  poll_socket(WSAPOLLFD *p, int ms) { return WSAPoll(p, 1, ms); }
typedef WSAPOLLFD PollFd;
static bool set_nonblocking(Socket s)  { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
static int  socket_send(Socket s, const u8 *p, u32 n) { return (int)send(s, (const char *)p, (int)n, SEND_FLAGS); }
static int  socket_recv(Socket s, u8 *p, u32 n)       { return (int)recv(s, (char *)p, (int)n, 0); }
static bool sockets_ready(void)
{
    static bool started;
    WSADATA data;
    if (!started) started = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    return started;
}
#elif defined(__EMSCRIPTEN__)
/* A browser only offers WebSockets. The server takes both on the same port. */
typedef int Socket;
static bool would_block(void)          { return true; }   /* web_socket_* return 0 when it is over */
static void close_socket(Socket s)     { web_socket_close(s); }
static int  socket_send(Socket s, const u8 *p, u32 n) { return web_socket_send(s, p, n); }
static int  socket_recv(Socket s, u8 *p, u32 n)       { return web_socket_recv(s, p, n); }
#else
typedef int Socket;
#define SOCKET_NONE (-1)
#define SEND_FLAGS  MSG_NOSIGNAL
static bool would_block(void)          { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
static bool connecting(void)           { return errno == EINPROGRESS; }
static void close_socket(Socket s)     { close(s); }
typedef struct pollfd PollFd;
static int  poll_socket(PollFd *p, int ms) { return poll(p, 1, ms); }
static bool set_nonblocking(Socket s)  { return fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK) == 0; }
static int  socket_send(Socket s, const u8 *p, u32 n) { return (int)send(s, p, n, SEND_FLAGS); }
static int  socket_recv(Socket s, u8 *p, u32 n)       { return (int)recv(s, p, n, 0); }
static bool sockets_ready(void)        { return true; }
#endif

#define RECV_CAPACITY (4u * NET_MAX_FRAME)
#define SEND_CAPACITY (64u * 1024u)

struct NetClient {
    Socket socket;
    bool   connected;
    u32    recv_len, recv_used;   /* recv_used: bytes of the message handed out last */
    u32    send_len;
    u8     recv[RECV_CAPACITY];
    u8     send[SEND_CAPACITY];
};

static NetClient *client_of(Socket s)
{
    NetClient *c = calloc(1, sizeof *c);
    if (!c) { close_socket(s); return NULL; }
    c->socket = s;
    c->connected = true;
    return c;
}

#ifdef __EMSCRIPTEN__

/* Returns at once: until the connection stands, what is sent waits in line. */
NetClient *net_connect(const char *host, u16 port, u32 timeout_ms)
{
    (void)timeout_ms;
    Socket s = web_socket_open(host, port);
    return s ? client_of(s) : NULL;
}

#else

static Socket connect_one(const struct addrinfo *a, u32 timeout_ms)
{
    Socket s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (s == SOCKET_NONE) return SOCKET_NONE;
    bool ok = set_nonblocking(s);
    if (ok && connect(s, a->ai_addr, (socklen_t)a->ai_addrlen) != 0) {
        PollFd p = { .fd = s, .events = POLLOUT };
        int error = 0;
        socklen_t size = sizeof error;
        ok = connecting() && poll_socket(&p, (int)timeout_ms) > 0 &&
             getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &size) == 0 && error == 0;
    }
    if (!ok) { close_socket(s); return SOCKET_NONE; }
    int on = 1;   /* inputs are tiny and must not wait for each other */
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
    return s;
}

NetClient *net_connect(const char *host, u16 port, u32 timeout_ms)
{
    if (!sockets_ready()) return NULL;
    char service[8];
    snprintf(service, sizeof service, "%u", (unsigned)port);
    struct addrinfo hints = { 0 }, *list = NULL;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, service, &hints, &list) != 0) return NULL;

    Socket s = SOCKET_NONE;
    for (struct addrinfo *a = list; a && s == SOCKET_NONE; a = a->ai_next) s = connect_one(a, timeout_ms);
    freeaddrinfo(list);
    return s == SOCKET_NONE ? NULL : client_of(s);
}

#endif

void net_close(NetClient *c)
{
    if (!c) return;
    close_socket(c->socket);
    free(c);
}

bool net_connected(const NetClient *c)    { return c->connected; }
u32  net_send_pending(const NetClient *c) { return c->send_len; }

static void flush(NetClient *c)
{
    while (c->connected && c->send_len > 0) {
        int n = socket_send(c->socket, c->send, c->send_len);
        if (n <= 0) {
            if (n < 0 && would_block()) return;
            c->connected = false;
            return;
        }
        c->send_len -= (u32)n;
        memmove(c->send, c->send + n, c->send_len);
    }
}

bool net_send(NetClient *c, NetWriter *w)
{
    if (!c->connected || !net_end(w)) return false;
    if (w->len > SEND_CAPACITY - c->send_len) flush(c);
    if (w->len > SEND_CAPACITY - c->send_len) { c->connected = false; return false; }
    memcpy(c->send + c->send_len, w->data, w->len);
    c->send_len += w->len;
    flush(c);
    return c->connected;
}

static bool next_frame(NetClient *c, NetEvent *event)
{
    c->recv_len -= c->recv_used;
    memmove(c->recv, c->recv + c->recv_used, c->recv_len);
    c->recv_used = 0;

    i32 size = net_frame_size(c->recv, c->recv_len);
    if (size < 0) c->connected = false;
    if (size <= 0) return false;
    c->recv_used = (u32)size;
    event->type = (NetMsg)c->recv[2];
    event->body = net_reader(c->recv + NET_FRAME_HEADER, (u32)size - NET_FRAME_HEADER);
    return true;
}

static void receive(NetClient *c)
{
    if (!c->connected || c->recv_len == RECV_CAPACITY) return;
    int n = socket_recv(c->socket, c->recv + c->recv_len, RECV_CAPACITY - c->recv_len);
    if (n > 0) c->recv_len += (u32)n;
    else if (n == 0 || !would_block()) c->connected = false;
}

bool net_poll(NetClient *c, NetEvent *event, u32 wait_ms)
{
    flush(c);
    if (next_frame(c, event)) return true;
    receive(c);
    if (next_frame(c, event)) return true;
    if (!c->connected || wait_ms == 0) return false;

#ifdef __EMSCRIPTEN__
    return false;   /* nothing arrives while a browser waits for us */
#else
    PollFd p = { .fd = c->socket, .events = (short)(POLLIN | (c->send_len ? POLLOUT : 0)) };
    if (poll_socket(&p, (int)wait_ms) > 0) {
        flush(c);
        receive(c);
    }
    return next_frame(c, event);
#endif
}

bool net_send_hello(NetClient *c, const u8 key[NET_KEY_BYTES], const char *name, u64 fingerprint)
{
    NetWriter w;
    net_begin(&w, NET_C_HELLO);
    net_put_u32(&w, NET_MAGIC);
    net_put_u16(&w, (u16)NET_PROTOCOL_VERSION);
    net_put_u32(&w, SIM_VERSION);
    net_put_u64(&w, fingerprint);
    net_put_bytes(&w, key, NET_KEY_BYTES);
    net_put_str(&w, name);
    return net_send(c, &w);
}

u64 net_time_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
#endif
}

bool net_random_bytes(void *out, u32 n)
{
#ifdef _WIN32
    u8 *p = out;
    for (u32 i = 0; i < n; ++i) {
        unsigned int v;
        if (rand_s(&v) != 0) return false;
        p[i] = (u8)v;
    }
    return true;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = fread(out, 1, n, f) == n;
    fclose(f);
    return ok;
#endif
}
