/* web.h - what the game must ask the browser. Only in the web build. */
#ifndef PG_WEB_H
#define PG_WEB_H

#include <stdbool.h>
#include <stddef.h>

/* Does the browser hold the mouse for us right now? */
bool web_mouse_locked(void);

/* The first picture is there: the page takes its loading screen away. */
void web_ready(void);

/* What the player pasted just now, or NULL. */
const char *web_pasted_text(void);
/* Works on plain http pages too, where the clipboard interface is missing. */
void web_copy_text(const char *text);

/* The server this page was set up for (web/config.js). */
void web_server_address(char *out, size_t size);

/* The browser stops drawing a page nobody sees, but a run goes on for the
 * others. While no picture is drawn, 'run' is called instead whenever the
 * server sends something, and at least about once a second. */
void web_run_unseen(void (*run)(void *arg), void *arg);
void web_frame_drawn(void);

#endif
