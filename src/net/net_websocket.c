#include "net_websocket.h"
#include "net_protocol.h"

#include <emscripten.h>

/* Everything received waits in `inbox`: a WebSocket cannot be told to pause. */
EM_JS(int, js_open, (const char *host_text, int port, int default_port), {
    let url = UTF8ToString(host_text);
    if (!url.startsWith('ws://') && !url.startsWith('wss://')) {
        if (url.includes(':')) url = '[' + url + ']';   /* a bare IPv6 address */
        url = location.protocol === 'https:' ? 'wss://' + url + (port ? ':' + port : "") + '/ws'
                                             : 'ws://' + url + ':' + (port || default_port) + '/ws';
    }
    const sockets = Module.polygameSockets || (Module.polygameSockets = { next: 1 });
    let ws;
    try { ws = new WebSocket(url); } catch (error) { console.warn(String(error)); return 0; }
    ws.binaryType = 'arraybuffer';
    const s = { ws, inbox: [], used: 0 };
    ws.onmessage = (event) => {
        if (event.data instanceof ArrayBuffer) s.inbox.push(new Uint8Array(event.data));
        if (Module.polygameUnseen) Module.polygameUnseen();   /* platform/web.h */
    };
    sockets[sockets.next] = s;
    return sockets.next++;
});

EM_JS(void, js_close, (int id), {
    const s = Module.polygameSockets[id];
    s.ws.onmessage = null;
    s.ws.close();
    delete Module.polygameSockets[id];
});

EM_JS(int, js_send, (int id, const void *data, int size), {
    const ws = Module.polygameSockets[id].ws;
    if (ws.readyState === WebSocket.CONNECTING) return -1;
    if (ws.readyState !== WebSocket.OPEN) return 0;
    ws.send(HEAPU8.slice(data, data + size));
    return size;
});

EM_JS(int, js_recv, (int id, void *out, int capacity), {
    const s = Module.polygameSockets[id];
    let n = 0;
    while (n < capacity && s.inbox.length) {
        const first = s.inbox[0];
        const part = first.subarray(s.used, s.used + capacity - n);
        HEAPU8.set(part, out + n);
        n += part.length;
        s.used += part.length;
        if (s.used === first.length) { s.inbox.shift(); s.used = 0; }
    }
    if (n) return n;
    return s.ws.readyState > WebSocket.OPEN ? 0 : -1;
});

int  web_socket_open(const char *host, u16 port)              { return js_open(host, port, (int)NET_DEFAULT_PORT); }
void web_socket_close(int socket)                             { js_close(socket); }
int  web_socket_send(int socket, const u8 *data, u32 size)    { return js_send(socket, data, (int)size); }
int  web_socket_recv(int socket, u8 *out, u32 capacity)       { return js_recv(socket, out, (int)capacity); }
