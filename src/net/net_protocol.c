#include "net_protocol.h"

#include <string.h>

/* ---------------------------------------------------------------- writer */

void net_begin(NetWriter *w, NetMsg type)
{
    w->len = 2;       /* the length goes here in net_end */
    w->ok = true;
    net_put_u8(w, (u8)type);
}

void net_put_bytes(NetWriter *w, const void *p, u32 n)
{
    if (!w->ok || n > sizeof w->data - w->len) { w->ok = false; return; }
    memcpy(w->data + w->len, p, n);
    w->len += n;
}

void net_put_u8(NetWriter *w, u8 v)   { net_put_bytes(w, &v, 1); }
void net_put_u16(NetWriter *w, u16 v) { net_put_u8(w, (u8)v);   net_put_u8(w, (u8)(v >> 8)); }
void net_put_u32(NetWriter *w, u32 v) { net_put_u16(w, (u16)v); net_put_u16(w, (u16)(v >> 16)); }
void net_put_u64(NetWriter *w, u64 v) { net_put_u32(w, (u32)v); net_put_u32(w, (u32)(v >> 32)); }

void net_put_str(NetWriter *w, const char *s)
{
    size_t n = strlen(s);
    if (n > 255) { w->ok = false; return; }
    net_put_u8(w, (u8)n);
    net_put_bytes(w, s, (u32)n);
}

bool net_end(NetWriter *w)
{
    u32 n = w->len - 2;
    w->data[0] = (u8)n;
    w->data[1] = (u8)(n >> 8);
    return w->ok;
}

/* ---------------------------------------------------------------- reader */

NetReader net_reader(const void *data, u32 size) { return (NetReader){ data, size, true }; }

void net_get_bytes(NetReader *r, void *out, u32 n)
{
    if (!r->ok || r->left < n) {
        r->ok = false;
        memset(out, 0, n);
        return;
    }
    memcpy(out, r->p, n);
    r->p += n;
    r->left -= n;
}

u8  net_get_u8(NetReader *r)  { u8 v; net_get_bytes(r, &v, 1); return v; }
u16 net_get_u16(NetReader *r) { u16 lo = net_get_u8(r);  return (u16)(lo | ((u16)net_get_u8(r) << 8)); }
u32 net_get_u32(NetReader *r) { u32 lo = net_get_u16(r); return lo | ((u32)net_get_u16(r) << 16); }
u64 net_get_u64(NetReader *r) { u64 lo = net_get_u32(r); return lo | ((u64)net_get_u32(r) << 32); }

void net_get_str(NetReader *r, char *out, u32 cap)
{
    out[0] = 0;
    u32 n = net_get_u8(r);
    if (n >= cap) { r->ok = false; return; }
    net_get_bytes(r, out, n);
    out[n] = 0;
    for (u32 i = 0; i < n; ++i)
        if (out[i] < 32 || out[i] > 126) { r->ok = false; out[0] = 0; return; }
}

i32 net_frame_size(const u8 *data, u32 size)
{
    if (size < 2) return 0;
    u32 n = (u32)data[0] | ((u32)data[1] << 8);
    if (n < 1 || n > 1u + NET_MAX_PAYLOAD) return -1;
    return size >= n + 2u ? (i32)(n + 2u) : 0;
}

/* ---------------------------------------------------------------- inputs */

/* A new SimInput field must travel too, or runs desync on the server:
 * encode and decode it, then bump NET_PROTOCOL_VERSION and this size. */
STATIC_ASSERT(sizeof(SimInput) == 10u + AETHRAN_SOURCE_MAX, "SimInput changed, see above");

enum {
    INPUT_MOVE    = 1u << 0,
    INPUT_YAW     = 1u << 1,
    INPUT_PITCH   = 1u << 2,
    INPUT_BUTTONS = 1u << 3,
    INPUT_COMMAND = 1u << 4,
    INPUT_SOURCE  = 1u << 5,
    INPUT_KNOWN   = (1u << 6) - 1u
};

u32 net_encode_input(u8 out[NET_INPUT_MAX_BYTES], const SimInput *in)
{
    u32 n = 1;
    u8 mask = 0;
    if (in->move_x || in->move_z) {
        mask |= INPUT_MOVE;
        out[n++] = (u8)in->move_x;
        out[n++] = (u8)in->move_z;
    }
    if (in->yaw_delta) {
        mask |= INPUT_YAW;
        out[n++] = (u8)in->yaw_delta;
        out[n++] = (u8)((u16)in->yaw_delta >> 8);
    }
    if (in->pitch_delta) {
        mask |= INPUT_PITCH;
        out[n++] = (u8)in->pitch_delta;
        out[n++] = (u8)((u16)in->pitch_delta >> 8);
    }
    if (in->buttons) {
        mask |= INPUT_BUTTONS;
        out[n++] = (u8)in->buttons;
        out[n++] = (u8)(in->buttons >> 8);
    }
    if (in->command != CMD_NONE) {
        mask |= INPUT_COMMAND;
        out[n++] = in->command;
        out[n++] = in->command_arg;
    }
    if (in->command == CMD_AETHRAN_CAST) {
        u32 len = 0;
        while (len < AETHRAN_SOURCE_MAX - 1u && in->aethran_source[len]) ++len;
        if (len) {
            mask |= INPUT_SOURCE;
            out[n++] = (u8)len;
            memcpy(out + n, in->aethran_source, len);
            n += len;
        }
    }
    out[0] = mask;
    return n;
}

void net_decode_input(NetReader *r, SimInput *out)
{
    memset(out, 0, sizeof *out);
    u8 mask = net_get_u8(r);
    if (mask & ~INPUT_KNOWN) { r->ok = false; return; }
    if (mask & INPUT_MOVE) {
        out->move_x = (i8)net_get_u8(r);
        out->move_z = (i8)net_get_u8(r);
        if (out->move_x < -SIM_INPUT_AXIS_MAX || out->move_z < -SIM_INPUT_AXIS_MAX) r->ok = false;
    }
    if (mask & INPUT_YAW)     out->yaw_delta   = (i16)net_get_u16(r);
    if (mask & INPUT_PITCH)   out->pitch_delta = (i16)net_get_u16(r);
    if (mask & INPUT_BUTTONS) out->buttons     = net_get_u16(r);
    if (mask & INPUT_COMMAND) {
        out->command     = net_get_u8(r);
        out->command_arg = net_get_u8(r);
    }
    if (mask & INPUT_SOURCE) {
        u32 len = net_get_u8(r);
        if (out->command != CMD_AETHRAN_CAST || len == 0 || len >= AETHRAN_SOURCE_MAX) { r->ok = false; return; }
        net_get_bytes(r, out->aethran_source, len);
        if (memchr(out->aethran_source, 0, len)) r->ok = false;
    }
}

/* ----------------------------------------------------------------- names */

bool net_name_valid(const char *name)
{
    size_t n = strlen(name);
    if (n < 2 || n > NET_NAME_MAX || name[0] == ' ' || name[n - 1] == ' ') return false;
    for (size_t i = 0; i < n; ++i) {
        char c = name[i];
        bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!word && !(c == ' ' && name[i - 1] != ' ')) return false;
    }
    return true;
}
