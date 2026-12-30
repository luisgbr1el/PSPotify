#ifndef PSPOTIFY_UI_H
#define PSPOTIFY_UI_H

#include <stddef.h>
#include "net.h"

int ui_init(void);
void ui_shutdown(void);
void ui_render(const NetState *net);
void ui_render_app(const void *app_ptr);
int ui_run_netconf_dialog(void);
int ui_run_osk(const char *desc_ascii, char *out_utf8, size_t out_cap);

#endif /* PSPOTIFY_UI_H */
