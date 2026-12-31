#include "web.h"

#include <emscripten.h>
#include <emscripten/html5.h>

EM_JS(void, js_server_address, (char *out, int size), {
    stringToUTF8(Module.polygameServer || "", out, size);
});

EM_JS(void, js_ready, (void), { Module.polygameReady(); });

bool web_mouse_locked(void)
{
    EmscriptenPointerlockChangeEvent state;
    return emscripten_get_pointerlock_status(&state) == EMSCRIPTEN_RESULT_SUCCESS && state.isActive;
}

void web_server_address(char *out, size_t size) { js_server_address(out, (int)size); }

void web_ready(void) { js_ready(); }

/* -------------------------------------------------------------- clipboard */

EM_JS(int, js_take_pasted, (char *out, int size), {
    if (!Module.polygamePaste) {
        Module.polygamePaste = { text: "", at: 0 };
        document.addEventListener('paste', (event) => {
            Module.polygamePaste = { text: event.clipboardData.getData('text').trim(), at: performance.now() };
            event.preventDefault();
        });
    }
    const { text, at } = Module.polygamePaste;
    Module.polygamePaste.text = "";
    if (!text || performance.now() - at > 1000) return 0;   /* meant for no field */
    stringToUTF8(text, out, size);
    return 1;
});

EM_JS(void, js_copy, (const char *text), {
    const copy = UTF8ToString(text);
    const by_hand = () => {
        const field = document.createElement('textarea');
        field.value = copy;
        document.body.append(field);
        field.select();
        document.execCommand('copy');
        field.remove();
        Module.canvas.focus();
    };
    if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(copy).catch(by_hand);
    else by_hand();
});

const char *web_pasted_text(void)
{
    static char text[256];
    return js_take_pasted(text, (int)sizeof text) ? text : NULL;
}

void web_copy_text(const char *text) { js_copy(text); }

/* ------------------------------------------------------ while nobody looks */

#define UNSEEN_AFTER_MS 250.0   /* no picture for this long: the page is hidden or covered */
#define UNSEEN_EVERY_MS 40.0

static struct { void (*run)(void *arg); void *arg; double drawn_ms, ran_ms; } unseen;

/* net_websocket.c calls it for every message, the page's timer once a second. */
EMSCRIPTEN_KEEPALIVE void web_unseen(void)
{
    double now = emscripten_get_now();
    if (!unseen.run || now - unseen.drawn_ms < UNSEEN_AFTER_MS || now - unseen.ran_ms < UNSEEN_EVERY_MS) return;
    unseen.ran_ms = now;
    unseen.run(unseen.arg);
}

EM_JS(void, js_watch_unseen, (void), {
    Module.polygameUnseen = () => _web_unseen();
    setInterval(Module.polygameUnseen, 1000);
});

void web_run_unseen(void (*run)(void *arg), void *arg)
{
    unseen.run = run;
    unseen.arg = arg;
    js_watch_unseen();
}

void web_frame_drawn(void) { unseen.drawn_ms = emscripten_get_now(); }
