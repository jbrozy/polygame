#include "websocket.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

/* ---------------------------------------------- SHA-1 and Base64, only for
 * the handshake: it proves we speak WebSocket and protects nothing. */

static u32 rotl(u32 v, u32 n) { return (v << n) | (v >> (32u - n)); }

static void sha1_block(u32 h[5], const u8 p[64])
{
    u32 w[80];
    for (u32 i = 0; i < 16; ++i) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (u32 i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (u32 i = 0; i < 80; ++i) {
        u32 f = i < 20 ? ((b & c) | (~b & d)) + 0x5A827999u
              : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1u
              : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDCu
                       : (b ^ c ^ d) + 0xCA62C1D6u;
        u32 t = rotl(a, 5) + f + e + w[i];
        e = d; d = c; c = rotl(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

/* For short texts: at most 119 bytes, two blocks. */
static void sha1(const char *text, u32 size, u8 out[20])
{
    u32 h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    u8 block[128] = { 0 };
    u32 total = size + 9u <= 64u ? 64u : 128u;
    memcpy(block, text, size);
    block[size] = 0x80;
    block[total - 2] = (u8)(size * 8u >> 8);
    block[total - 1] = (u8)(size * 8u);
    for (u32 at = 0; at < total; at += 64) sha1_block(h, block + at);
    for (u32 i = 0; i < 20; ++i) out[i] = (u8)(h[i / 4] >> (24u - 8u * (i % 4)));
}

static void base64_20(const u8 in[20], char out[29])
{
    static const char DIGITS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (u32 i = 0; i < 7; ++i) {
        u32 v = (u32)in[3 * i] << 16 | (u32)in[3 * i + 1] << 8 | (i < 6 ? in[3 * i + 2] : 0u);
        for (u32 k = 0; k < 4; ++k) out[4 * i + k] = DIGITS[v >> (18u - 6u * k) & 63u];
    }
    out[27] = '=';
    out[28] = 0;
}

/* ------------------------------------------------------------- handshake */

#define KEY_CHARS 24u

/* Copies the value of a header line into out, without the spaces around it. */
static bool header_value(const char *line, u32 len, const char *name, char *out, u32 cap)
{
    u32 n = (u32)strlen(name);
    if (len <= n || line[n] != ':' || strncasecmp(line, name, n) != 0) return false;
    line += n + 1;
    len -= n + 1;
    while (len && (*line == ' ' || *line == '\t')) { ++line; --len; }
    while (len && (line[len - 1] == ' ' || line[len - 1] == '\t')) --len;
    if (len >= cap) return false;
    memcpy(out, line, len);
    out[len] = 0;
    return true;
}

WsHandshake ws_handshake(const u8 *data, u32 size, u32 *used, char reply[WS_REPLY_MAX], char forwarded[WS_ADDRESS_MAX])
{
    const char *text = (const char *)data;
    u32 end = 0;
    for (u32 i = 3; i < size && !end; ++i) if (memcmp(text + i - 3, "\r\n\r\n", 4) == 0) end = i + 1;
    if (!end) return WS_MORE;
    *used = end;
    forwarded[0] = 0;

    char key[KEY_CHARS + 1] = "", value[1024];
    bool upgrade = false, version = false;
    for (u32 at = 0; at < end;) {
        u32 stop = at;
        while (text[stop] != '\r') ++stop;      /* there is one: the request ends with it */
        const char *line = text + at;
        u32 len = stop - at;
        if (header_value(line, len, "Upgrade", value, sizeof value)) upgrade = strcasecmp(value, "websocket") == 0;
        else if (header_value(line, len, "Sec-WebSocket-Version", value, sizeof value)) version = strcmp(value, "13") == 0;
        else if (header_value(line, len, "Sec-WebSocket-Key", value, sizeof value)) {
            if (strlen(value) == KEY_CHARS) memcpy(key, value, sizeof key);
        } else if (header_value(line, len, "X-Forwarded-For", value, sizeof value)) {
            const char *last = strrchr(value, ',');
            last = last ? last + 1 : value;
            while (*last == ' ') ++last;
            snprintf(forwarded, WS_ADDRESS_MAX, "%.*s", (int)WS_ADDRESS_MAX - 1, last);
        }
        at = stop + 1;
        if (at < end && text[at] == '\n') ++at;
    }
    if (!upgrade || !version || !key[0]) {
        snprintf(reply, WS_REPLY_MAX, "HTTP/1.1 426 Upgrade Required\r\nUpgrade: websocket\r\nConnection: close, Upgrade\r\n"
                 "Content-Type: text/plain\r\nContent-Length: 36\r\n\r\nPolygame server. The game goes here.");
        return WS_REFUSE;
    }
    char joined[KEY_CHARS + 37], accept[29];
    u8 digest[20];
    snprintf(joined, sizeof joined, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    sha1(joined, (u32)strlen(joined), digest);
    base64_20(digest, accept);
    snprintf(reply, WS_REPLY_MAX, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
             "Sec-WebSocket-Accept: %s\r\n\r\n", accept);
    return WS_ACCEPT;
}

/* ---------------------------------------------------------------- frames */

/* The header's full size, as far as its first two bytes are there. */
static u32 header_size(const WsReader *r)
{
    if (r->header_len < 2) return 2;
    u32 len = r->header[1] & 0x7Fu;
    return 2u + (len == 126u ? 2u : len == 127u ? 8u : 0u) + 4u;
}

/* A complete header: what frame begins here? False if it breaks the rules. */
static bool begin_frame(WsReader *r)
{
    const u8 *h = r->header;
    bool final = h[0] & 0x80u;
    u32 op = h[0] & 0x0Fu, len = h[1] & 0x7Fu;
    if (h[0] & 0x70u || !(h[1] & 0x80u)) return false;   /* no extensions; clients must mask */
    r->left = len;
    if (len >= 126u) {
        r->left = 0;
        for (u32 i = 0, n = len == 126u ? 2u : 8u; i < n; ++i) r->left = r->left << 8 | h[2 + i];
    }
    r->mask_at = 0;
    r->control_len = 0;
    if (op == WS_OP_CLOSE || op == WS_OP_PING || op == WS_OP_PONG) {
        if (!final || len > WS_MAX_CONTROL) return false;
    } else if (op == 0) {
        op = WS_OP_BINARY;       /* the game data is a stream: how it is cut does not matter */
    } else if (op != WS_OP_BINARY) {
        return false;            /* text is not ours */
    }
    r->opcode = (u8)op;
    return true;
}

WsEvent ws_read(WsReader *r, u8 *data, u32 *size, u32 *used)
{
    u32 in = 0, out = 0;
    WsEvent event = WS_NOTHING;
    while (event == WS_NOTHING) {
        if (!r->opcode) {
            if (in == *size) break;
            r->header[r->header_len++] = data[in++];
            if (r->header_len < header_size(r)) continue;
            if (!begin_frame(r)) { event = WS_BROKEN; break; }
        }
        const u8 *mask = r->header + r->header_len - 4;
        for (; r->left > 0 && in < *size; --r->left) {
            u8 byte = data[in++] ^ mask[r->mask_at++ & 3u];
            if (r->opcode == WS_OP_BINARY) data[out++] = byte;
            else r->control[r->control_len++] = byte;
        }
        if (r->left > 0) break;
        if (r->opcode == WS_OP_PING) event = WS_PING;
        if (r->opcode == WS_OP_CLOSE) event = WS_CLOSE;
        r->opcode = 0;
        r->header_len = 0;
    }
    *size = out;
    *used = in;
    return event;
}

u32 ws_header(u8 out[WS_MAX_HEADER], u32 opcode, u32 payload)
{
    out[0] = (u8)(0x80u | opcode);
    if (payload < 126u) { out[1] = (u8)payload; return 2; }
    out[1] = 126u;
    out[2] = (u8)(payload >> 8);
    out[3] = (u8)payload;
    return 4;
}
