#include "ui.h"
#include "app.h"
#include "cspot_player.h"
#include "i18n.h"
#include "image.h"

#include <pspdisplay.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psputility.h>
#include <intraFont.h>
#include <stdio.h>
#include <string.h>

#define BUF_WIDTH  512
#define SCR_WIDTH  480
#define SCR_HEIGHT 272

/* Paleta Spotify Flat (formato ABGR para PSP GU) */
#define COL_BG           0xFF121212
#define COL_SURFACE      0xFF181818
#define COL_CARD         0xFF1E1E1E
#define COL_COVER_BG     0xFF222222
#define COL_SEL_BG       0xFF242424
#define COL_SELECTED     0xFF282828
#define COL_BORDER       0xFF2A2A2A
#define COL_TRACK_BG     0xFF333333
#define COL_INPUT_BORDER 0xFF3E3E3E
#define COL_GREEN        0xFF54B91D
#define COL_WHITE        0xFFFFFFFF
#define COL_GRAY         0xFFB3B3B3
#define COL_MUTED        0xFF6A6A6A
#define COL_YELLOW       0xFF239BF5
#define COL_RED          0xFF2914E9
#define COL_BLACK        0xFF000000

static unsigned int __attribute__((aligned(16))) gu_list[262144];
static intraFont *font_latin = NULL;
static unsigned int g_frame = 0;

typedef struct {
    unsigned int color;
    float x, y, z;
} GuRectVertex;

static void draw_rect(int x, int y, int w, int h, unsigned int abgr) {
    if (w <= 0 || h <= 0) {
        return;
    }
    GuRectVertex *v = (GuRectVertex *)sceGuGetMemory(2 * sizeof(GuRectVertex));
    v[0].color = abgr;
    v[0].x = (float)x;
    v[0].y = (float)y;
    v[0].z = 0.0f;
    v[1].color = abgr;
    v[1].x = (float)(x + w);
    v[1].y = (float)(y + h);
    v[1].z = 0.0f;
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

static void draw_box_border(int x, int y, int w, int h, unsigned int fill, unsigned int border) {
    draw_rect(x, y, w, h, border);
    draw_rect(x + 1, y + 1, w - 2, h - 2, fill);
}

static void format_time_ms(int ms, char *out, size_t cap) {
    if (ms < 0) ms = 0;
    int sec = ms / 1000;
    snprintf(out, cap, "%d:%02d", sec / 60, sec % 60);
}

static void draw_ellipsized_text(int x, int y, int max_w, float scale, unsigned int color, const char *text) {
    if (!font_latin || !text) return;
    intraFontSetStyle(font_latin, scale, color, COL_BLACK, 0.0f, 0);
    if (intraFontMeasureText(font_latin, text) <= (float)max_w) {
        intraFontPrint(font_latin, (float)x, (float)y, text);
        return;
    }
    char buf[140];
    snprintf(buf, sizeof(buf), "%s", text);
    size_t len = strlen(buf);
    while (len > 1) {
        buf[len - 1] = '\0';
        len--;
        char tmp[144];
        snprintf(tmp, sizeof(tmp), "%s...", buf);
        if (intraFontMeasureText(font_latin, tmp) <= (float)max_w) {
            intraFontPrint(font_latin, (float)x, (float)y, tmp);
            return;
        }
    }
    intraFontPrint(font_latin, (float)x, (float)y, "...");
}

static void draw_marquee_text(int x, int y, int max_w, float scale, unsigned int color, const char *text) {
    if (!font_latin || !text) return;
    static char s_last_title[128] = "";
    static unsigned int s_start_frame = 0;
    if (strcmp(s_last_title, text) != 0) {
        snprintf(s_last_title, sizeof(s_last_title), "%s", text);
        s_start_frame = g_frame;
    }

    intraFontSetStyle(font_latin, scale, color, COL_BLACK, 0.0f, 0);
    float tw = intraFontMeasureText(font_latin, text);
    if (tw <= (float)max_w) {
        intraFontPrint(font_latin, (float)x, (float)y, text);
        return;
    }

    int overflow = (int)(tw - (float)max_w) + 8;
    unsigned int elapsed = g_frame - s_start_frame;
    unsigned int pause_frames = 90;
    unsigned int cycle = (pause_frames * 2) + (unsigned int)(overflow * 2);
    unsigned int t = elapsed % cycle;
    int offset = 0;
    if (t < pause_frames) {
        offset = 0;
    } else if (t < pause_frames + (unsigned int)overflow) {
        offset = (int)(t - pause_frames);
    } else if (t < (pause_frames * 2) + (unsigned int)overflow) {
        offset = overflow;
    } else {
        offset = overflow - (int)(t - (pause_frames * 2) - (unsigned int)overflow);
    }

    sceGuScissor(x, y - 16, x + max_w, y + 6);
    intraFontPrint(font_latin, (float)(x - offset), (float)y, text);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
}

static void draw_arrow_up(int x, int y, unsigned int col) {
    draw_rect(x + 3, y, 1, 1, col);
    draw_rect(x + 2, y + 1, 3, 1, col);
    draw_rect(x + 1, y + 2, 5, 1, col);
    draw_rect(x, y + 3, 7, 1, col);
    draw_rect(x + 2, y + 4, 3, 3, col);
}

static void draw_arrow_down(int x, int y, unsigned int col) {
    draw_rect(x + 2, y, 3, 3, col);
    draw_rect(x, y + 3, 7, 1, col);
    draw_rect(x + 1, y + 4, 5, 1, col);
    draw_rect(x + 2, y + 5, 3, 1, col);
    draw_rect(x + 3, y + 6, 1, 1, col);
}

static void draw_arrow_left(int x, int y, unsigned int col) {
    draw_rect(x, y + 3, 1, 1, col);
    draw_rect(x + 1, y + 2, 1, 3, col);
    draw_rect(x + 2, y + 1, 1, 5, col);
    draw_rect(x + 3, y, 1, 7, col);
    draw_rect(x + 4, y + 2, 3, 3, col);
}

static void draw_arrow_right(int x, int y, unsigned int col) {
    draw_rect(x, y + 2, 3, 3, col);
    draw_rect(x + 3, y, 1, 7, col);
    draw_rect(x + 4, y + 1, 1, 5, col);
    draw_rect(x + 5, y + 2, 1, 3, col);
    draw_rect(x + 6, y + 3, 1, 1, col);
}

static void draw_psp_icon(int x, int y, const char *type, unsigned int bg) {
    if (strcmp(type, "SQR") == 0) {
        draw_box_border(x, y, 8, 8, bg, 0xFFD080E0);
    } else if (strcmp(type, "TRI") == 0) {
        draw_rect(x + 3, y, 2, 2, COL_GREEN);
        draw_rect(x + 2, y + 2, 4, 2, COL_GREEN);
        draw_rect(x + 1, y + 4, 6, 2, COL_GREEN);
        draw_rect(x, y + 6, 8, 2, COL_GREEN);
        draw_rect(x + 3, y + 4, 2, 2, bg);
        draw_rect(x + 2, y + 5, 4, 2, bg);
    } else if (strcmp(type, "O") == 0) {
        draw_rect(x + 2, y, 4, 1, 0xFF6666FF);
        draw_rect(x + 2, y + 7, 4, 1, 0xFF6666FF);
        draw_rect(x, y + 2, 1, 4, 0xFF6666FF);
        draw_rect(x + 7, y + 2, 1, 4, 0xFF6666FF);
        draw_rect(x + 1, y + 1, 1, 1, 0xFF6666FF);
        draw_rect(x + 6, y + 1, 1, 1, 0xFF6666FF);
        draw_rect(x + 1, y + 6, 1, 1, 0xFF6666FF);
        draw_rect(x + 6, y + 6, 1, 1, 0xFF6666FF);
    } else if (strcmp(type, "X") == 0) {
        unsigned int col = 0xFFFFA366;
        for (int i = 0; i < 8; i++) {
            draw_rect(x + i, y + i, 2, 1, col);
            draw_rect(x + 6 - i, y + i, 2, 1, col);
        }
    } else if (strcmp(type, "<") == 0) {
        draw_arrow_left(x, y, COL_WHITE);
    } else if (strcmp(type, ">") == 0) {
        draw_arrow_right(x, y, COL_WHITE);
    } else if (strcmp(type, "^ / v") == 0) {
        draw_arrow_up(x, y, COL_WHITE);
        draw_arrow_down(x + 9, y, COL_WHITE);
    } else if (strcmp(type, "< / >") == 0) {
        draw_arrow_left(x, y, COL_WHITE);
        draw_arrow_right(x + 9, y, COL_WHITE);
    } else if (strcmp(type, "L / R") == 0) {
        draw_box_border(x, y - 1, 10, 10, COL_CARD, COL_GRAY);
        draw_box_border(x + 12, y - 1, 10, 10, COL_CARD, COL_GRAY);
        if (font_latin) {
            intraFontSetStyle(font_latin, 0.42f, COL_WHITE, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, (float)(x + 3), (float)(y + 7), "L");
            intraFontPrint(font_latin, (float)(x + 15), (float)(y + 7), "R");
        }
    }
}

static void draw_heart_icon(int x, int y, unsigned int col) {
    draw_rect(x + 1, y + 1, 3, 2, col);
    draw_rect(x + 6, y + 1, 3, 2, col);
    draw_rect(x, y + 2, 10, 3, col);
    draw_rect(x + 1, y + 5, 8, 2, col);
    draw_rect(x + 3, y + 7, 4, 1, col);
    draw_rect(x + 4, y + 8, 2, 1, col);
}

static int draw_badge_hint(int x, int y, const char *key, const char *label) {
    bool is_4 = (strcmp(key, "SQR") == 0 || strcmp(key, "TRI") == 0 ||
                 strcmp(key, "O") == 0 || strcmp(key, "X") == 0 ||
                 strcmp(key, "<") == 0 || strcmp(key, ">") == 0);
    bool is_pair = (strcmp(key, "^ / v") == 0 || strcmp(key, "< / >") == 0);
    bool is_lr = (strcmp(key, "L / R") == 0);
    int kw = is_4 ? 16 : (is_pair ? 24 : (is_lr ? 30 : ((int)strlen(key) * 6 + 10)));
    draw_rect(x, y, kw, 14, COL_SELECTED);
    if (is_4 || is_pair || is_lr) {
        draw_psp_icon(x + 4, y + 3, key, COL_SELECTED);
    } else if (font_latin && key[0]) {
        intraFontSetStyle(font_latin, 0.46f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, (float)(x + 5), (float)(y + 11), key);
    }
    if (font_latin && label[0]) {
        intraFontSetStyle(font_latin, 0.46f, COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, (float)(x + kw + 4), (float)(y + 11), label);
    }
    return x + kw + (label[0] ? (4 + (int)strlen(label) * 6 + 10) : 0);
}

int ui_init(void) {
    sceGuInit();
    sceGuStart(GU_DIRECT, gu_list);

    sceGuDrawBuffer(GU_PSM_8888, (void *)0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, (void *)0x88000, BUF_WIDTH);
    sceGuDepthBuffer((void *)0x110000, BUF_WIDTH);

    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuClearColor(COL_BG);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(0, 0);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    intraFontInit();
    font_latin = intraFontLoad("flash0:/font/ltn0.pgf", INTRAFONT_CACHE_MED | INTRAFONT_STRING_UTF8);
    if (!font_latin) {
        font_latin = intraFontLoad("flash0:/font/ltn8.pgf", INTRAFONT_CACHE_MED | INTRAFONT_STRING_UTF8);
    }
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.62f, COL_WHITE, COL_BLACK, 0.0f, 0);
    }

    return 0;
}

void ui_shutdown(void) {
    if (font_latin) {
        intraFontUnload(font_latin);
        font_latin = NULL;
    }
    intraFontShutdown();
    sceGuTerm();
}

static void draw_header(const AppState *app) {
    draw_rect(0, 0, SCR_WIDTH, 29, COL_SURFACE);
    draw_rect(0, 29, SCR_WIDTH, 1, COL_BORDER);

    if (app->loading) {
        int bar_w = 88;
        int pos = (int)((g_frame * 6) % (SCR_WIDTH + bar_w)) - bar_w;
        int x0 = pos < 0 ? 0 : pos;
        int x1 = pos + bar_w;
        if (x1 > SCR_WIDTH) x1 = SCR_WIDTH;
        draw_rect(x0, 0, x1 - x0, 2, COL_GREEN);
    }

    if (!font_latin) {
        return;
    }

    const char *tabs[5] = {
        i18n_get(STR_TAB_HOME),
        i18n_get(STR_TAB_SEARCH),
        i18n_get(STR_TAB_PLAYING),
        i18n_get(STR_TAB_NET),
        i18n_get(STR_TAB_SETTINGS)
    };
    int x = 12;
    for (int i = 0; i < 5; i++) {
        bool active = ((int)app->screen == i);
        intraFontSetStyle(font_latin, 0.56f, active ? COL_WHITE : COL_GRAY, COL_BLACK, 0.0f, 0);
        int tw = (int)intraFontMeasureText(font_latin, tabs[i]);
        if (tw < 20) tw = 20;
        if (active) {
            draw_rect(x, 27, tw, 2, COL_GREEN);
        }
        intraFontPrint(font_latin, (float)x, 20.0f, tabs[i]);
        x += tw + 16;
    }

    unsigned int dot_col = COL_RED;
    const char *net_lbl = i18n_get(STR_NET_OFFLINE);
    if (app->net.wifi_connected) {
        dot_col = COL_GREEN;
        net_lbl = i18n_get(STR_NET_ONLINE);
    } else if (app->loading) {
        dot_col = COL_YELLOW;
        net_lbl = i18n_get(STR_NET_CONNECTING);
    }

    intraFontSetStyle(font_latin, 0.48f, dot_col, COL_BLACK, 0.0f, 0);
    int nw = (int)intraFontMeasureText(font_latin, net_lbl);
    int rx = SCR_WIDTH - 12 - nw - 10;
    draw_rect(rx, 12, 6, 6, dot_col);
    intraFontPrint(font_latin, (float)(rx + 10), 19.0f, net_lbl);
}

static void draw_scrollbar(int x, int y, int h, int total, int visible, int start) {
    if (total <= visible) {
        return;
    }
    draw_rect(x, y, 3, h, COL_BORDER);
    int thumb_h = (h * visible) / total;
    if (thumb_h < 14) thumb_h = 14;
    int max_start = total - visible;
    int thumb_y = y + ((h - thumb_h) * start) / (max_start > 0 ? max_start : 1);
    draw_rect(x, thumb_y, 3, thumb_h, COL_MUTED);
}

static void draw_list_rows(int start_y, int visible, const MediaItem *items, int count, int selected, const char *empty_msg, bool show_dur, bool is_loading) {
    if (count <= 0) {
        draw_box_border(12, start_y, SCR_WIDTH - 24, 48, COL_CARD, COL_BORDER);
        if (font_latin) {
            intraFontSetStyle(font_latin, 0.54f, COL_GRAY, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, 24.0f, (float)(start_y + 29), empty_msg);
        }
        return;
    }

    int start = 0;
    if (selected >= visible) {
        start = selected - visible + 1;
    }

    int row_w = (count > visible) ? (SCR_WIDTH - 32) : (SCR_WIDTH - 24);
    int y = start_y;
    for (int i = start; i < count && i < start + visible; i++) {
        bool is_sel = (i == selected);
        draw_rect(12, y, row_w, 34, is_sel ? COL_SEL_BG : COL_CARD);
        if (is_sel) {
            draw_rect(12, y, 3, 34, COL_GREEN);
        }

        bool is_liked = (strcmp(items[i].id, "__LIKED__") == 0);
        if (is_liked) {
            draw_rect(20, y + 5, 24, 24, COL_GREEN);
            draw_heart_icon(27, y + 12, COL_WHITE);
        } else {
            draw_box_border(20, y + 5, 24, 24, COL_SELECTED, COL_TRACK_BG);
            if (font_latin && items[i].title[0]) {
                char init[2] = { items[i].title[0], '\0' };
                intraFontSetStyle(font_latin, 0.52f, is_sel ? COL_GREEN : COL_GRAY, COL_BLACK, 0.0f, 0);
                intraFontPrint(font_latin, 28.0f, (float)(y + 22), init);
            }
        }

        if (font_latin) {
            intraFontSetStyle(font_latin, 0.58f, is_sel ? COL_GREEN : COL_WHITE, COL_BLACK, 0.0f, 0);
            intraFontPrintf(font_latin, 52.0f, (float)(y + 14), "%.38s", items[i].title);

            const char *sub = items[i].subtitle;
            if (is_loading && (strstr(sub, "0 faixas") || strstr(sub, "0 tracks"))) {
                sub = i18n_get(STR_LOADING_DOTS);
            }
            intraFontSetStyle(font_latin, 0.48f, COL_GRAY, COL_BLACK, 0.0f, 0);
            intraFontPrintf(font_latin, 52.0f, (float)(y + 28), "%.48s", sub);

            if (show_dur && items[i].duration_ms > 0) {
                char dstr[16];
                format_time_ms(items[i].duration_ms, dstr, sizeof(dstr));
                intraFontSetStyle(font_latin, 0.48f, COL_MUTED, COL_BLACK, 0.0f, 0);
                intraFontPrint(font_latin, (float)(12 + row_w - 36), (float)(y + 20), dstr);
            }
        }
        y += 37;
    }

    draw_scrollbar(SCR_WIDTH - 15, start_y, visible * 37 - 3, count, visible, start);
}

static void draw_home_screen(const AppState *app) {
    if (!app->showing_tracks) {
        const char *filters[4] = {
            i18n_get(STR_FILTER_ALL),
            i18n_get(STR_FILTER_PLAYLISTS),
            i18n_get(STR_FILTER_ALBUMS),
            i18n_get(STR_FILTER_SINGLES)
        };
        int fx = 12;
        for (int i = 0; i < 4; i++) {
            bool active = ((int)app->library_filter == i);
            int tw = font_latin ? (int)intraFontMeasureText(font_latin, filters[i]) : 36;
            int pw = tw + 14;
            draw_box_border(fx, 35, pw, 17, active ? COL_SEL_BG : COL_CARD,
                            active ? COL_GREEN : COL_BORDER);
            if (font_latin) {
                intraFontSetStyle(font_latin, 0.46f, active ? COL_GREEN : COL_GRAY, COL_BLACK, 0.0f, 0);
                intraFontPrint(font_latin, (float)(fx + 7), 47.0f, filters[i]);
            }
            fx += pw + 6;
        }

        if (font_latin && app->home_count > 0) {
            char cnt[32];
            snprintf(cnt, sizeof(cnt), "%d %s", app->home_count, i18n_get(STR_UNIT_PLAYLISTS));
            intraFontSetStyle(font_latin, 0.46f, COL_GRAY, COL_BLACK, 0.0f, 0);
            int cw = (int)intraFontMeasureText(font_latin, cnt);
            intraFontPrint(font_latin, (float)(SCR_WIDTH - 12 - cw), 47.0f, cnt);
        }
    } else if (font_latin) {
        intraFontSetStyle(font_latin, 0.60f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 12.0f, 49.0f, "%.38s",
                        app->current_container_title[0] ? app->current_container_title : i18n_get(STR_HOME_TRACKS));
        if (app->home_count > 0) {
            char cnt[32];
            snprintf(cnt, sizeof(cnt), "%d %s", app->home_count, i18n_get(STR_UNIT_TRACKS));
            intraFontSetStyle(font_latin, 0.46f, COL_GRAY, COL_BLACK, 0.0f, 0);
            int cw = (int)intraFontMeasureText(font_latin, cnt);
            intraFontPrint(font_latin, (float)(SCR_WIDTH - 12 - cw), 49.0f, cnt);
        }
    }

    draw_list_rows(58, 5, app->home_items, app->home_count, app->home_selected,
                   app->auth.authenticated ? i18n_get(STR_HOME_EMPTY_AUTH)
                                           : i18n_get(STR_HOME_EMPTY_NOAUTH),
                   app->showing_tracks, app->loading);
}

static void draw_search_screen(const AppState *app) {
    draw_box_border(12, 38, SCR_WIDTH - 24, 24, COL_SELECTED,
                    app->search_query[0] ? COL_INPUT_BORDER : COL_GREEN);
    draw_badge_hint(18, 43, "SQR", "");
    if (font_latin) {
        if (app->search_query[0]) {
            intraFontSetStyle(font_latin, 0.54f, COL_WHITE, COL_BLACK, 0.0f, 0);
            intraFontPrintf(font_latin, 42.0f, 54.0f, "%.52s", app->search_query);
        } else {
            intraFontSetStyle(font_latin, 0.52f, COL_MUTED, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, 42.0f, 54.0f, i18n_get(STR_SEARCH_PLACEHOLDER));
        }
    }

    draw_list_rows(66, 5, app->search_items, app->search_count, app->search_selected,
                   i18n_get(STR_SEARCH_EMPTY), true, app->loading);
}

static void draw_now_playing(const AppState *app) {
    const NowPlayingState *np = &app->now_playing;

    /* Coluna esquerda: Capa 116x116 */
    draw_box_border(16, 44, 116, 116, COL_COVER_BG, COL_TRACK_BG);
    if (np->cover_tex && np->cover_tex->valid) {
        image_draw_tex(np->cover_tex, 18, 46, 112, 112);
    } else {
        draw_rect(62, 72, 4, 28, COL_MUTED);
        draw_rect(62, 72, 22, 4, COL_MUTED);
        draw_rect(80, 72, 4, 24, COL_MUTED);
        draw_rect(54, 94, 12, 8, COL_MUTED);
        draw_rect(72, 90, 12, 8, COL_MUTED);
        if (font_latin) {
            intraFontSetStyle(font_latin, 0.48f, COL_MUTED, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, 48.0f, 124.0f, i18n_get(STR_NP_NO_COVER));
        }
    }

    /* Coluna direita: Metadados com marquee + truncagem limpa */
    if (font_latin) {
        draw_marquee_text(146, 62, 320, 0.72f, COL_WHITE,
                          np->title[0] ? np->title : i18n_get(STR_NP_NO_TRACK));
        draw_ellipsized_text(146, 83, 320, 0.56f, COL_GRAY,
                             np->artist[0] ? np->artist : "-");
        draw_ellipsized_text(146, 102, 320, 0.48f, COL_MUTED,
                             np->album[0] ? np->album : "-");
    }

    /* Badge Tocando / Pausado com icone geometrico */
    draw_box_border(146, 114, 82, 18, COL_SEL_BG, np->is_playing ? COL_GREEN : COL_TRACK_BG);
    if (np->is_playing) {
        draw_rect(154, 119, 2, 8, COL_GREEN);
        draw_rect(156, 120, 2, 6, COL_GREEN);
        draw_rect(158, 121, 2, 4, COL_GREEN);
        draw_rect(160, 122, 1, 2, COL_GREEN);
    } else {
        draw_rect(154, 119, 2, 8, COL_GRAY);
        draw_rect(158, 119, 2, 8, COL_GRAY);
    }
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.48f, np->is_playing ? COL_GREEN : COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 166.0f, 127.0f,
                       np->is_playing ? i18n_get(STR_NP_PLAYING) : i18n_get(STR_NP_PAUSED));
    }

    /* Barra de volume compacta */
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.48f, COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 146.0f, 153.0f, i18n_get(STR_NP_VOL));
    }
    int vol_x = 172, vol_y = 147, vol_w = 190, vol_h = 5;
    draw_rect(vol_x, vol_y, vol_w, vol_h, COL_TRACK_BG);
    int vol_fill = (np->volume * vol_w) / 100;
    if (vol_fill > vol_w) vol_fill = vol_w;
    if (vol_fill > 0) draw_rect(vol_x, vol_y, vol_fill, vol_h, COL_GREEN);
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.48f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 370.0f, 153.0f, "%d%%", np->volume);
    }

    if (app->show_debug && font_latin) {
        intraFontSetStyle(font_latin, 0.44f, COL_MUTED, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 146.0f, 172.0f, "%.44s", cspot_player_status());
    }

    /* Barra de progresso de ponta a ponta */
    int bar_x = 16, bar_y = 190, bar_w = SCR_WIDTH - 32, bar_h = 5;
    draw_rect(bar_x, bar_y, bar_w, bar_h, COL_TRACK_BG);
    if (np->duration_ms > 0) {
        int fill = (int)(((long long)np->progress_ms * bar_w) / np->duration_ms);
        if (fill > bar_w) fill = bar_w;
        if (fill > 0) draw_rect(bar_x, bar_y, fill, bar_h, COL_GREEN);
    }

    if (font_latin) {
        char t_cur[16], t_tot[16];
        format_time_ms(np->progress_ms, t_cur, sizeof(t_cur));
        format_time_ms(np->duration_ms, t_tot, sizeof(t_tot));
        intraFontSetStyle(font_latin, 0.48f, COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 16.0f, 210.0f, t_cur);
        intraFontPrint(font_latin, 434.0f, 210.0f, t_tot);
    }
    const char *pp_lbl = i18n_get(STR_FTR_PLAY_PAUSE);
    int pp_w = 16 + 4 + (int)strlen(pp_lbl) * 6 + 10;
    int total_w = 16 + 6 + pp_w + 16;
    int cx = (SCR_WIDTH - total_w) / 2;
    cx = draw_badge_hint(cx, 222, "<", "");
    cx += 6;
    cx = draw_badge_hint(cx, 222, "X", pp_lbl);
    draw_badge_hint(cx, 222, ">", "");
}

static void draw_login_screen(const AppState *app) {
    /* Cartao Esquerdo: Conta Spotify */
    draw_box_border(12, 42, 222, 194, COL_CARD, COL_BORDER);
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.58f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 22.0f, 64.0f, i18n_get(STR_NET_CARD_ACCOUNT));
    }
    draw_box_border(22, 74, 108, 18, COL_SEL_BG, app->auth.authenticated ? COL_GREEN : COL_RED);
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.48f, app->auth.authenticated ? COL_GREEN : COL_RED, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 30.0f, 87.0f,
                       app->auth.authenticated ? i18n_get(STR_NET_AUTHENTICATED) : i18n_get(STR_NET_DISCONNECTED));

        intraFontSetStyle(font_latin, 0.48f, COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 22.0f, 114.0f, "%s: %s",
                        i18n_get(STR_NET_CLIENT_ID),
                        app->auth.has_client_id ? i18n_get(STR_NET_CFG_OK) : i18n_get(STR_NET_CFG_MISSING));
        intraFontPrintf(font_latin, 22.0f, 134.0f, "%s: %s",
                        i18n_get(STR_NET_ORIGIN),
                        app->auth.authenticated ? i18n_get(STR_NET_MEMSTICK) : i18n_get(STR_NET_WAITING));
        intraFontPrintf(font_latin, 22.0f, 154.0f, "%.28s",
                        strstr(app->auth.status_msg, "Memory") ? i18n_get(STR_NET_SESSION_ACTIVE) : app->auth.status_msg);

        if (app->auth.portal_running && app->net.ip_addr[0]) {
            intraFontSetStyle(font_latin, 0.48f, COL_GREEN, COL_BLACK, 0.0f, 0);
            intraFontPrintf(font_latin, 22.0f, 182.0f, "http://%s:%d/",
                            app->net.ip_addr, SPOTIFY_AUTH_PORT);
        }
    }

    /* Cartao Direito: Rede & Conexao */
    draw_box_border(246, 42, 222, 194, COL_CARD, COL_BORDER);
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.58f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 256.0f, 64.0f, i18n_get(STR_NET_CARD_CONN));

        intraFontSetStyle(font_latin, 0.48f, app->net.wifi_connected ? COL_GREEN : COL_RED, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 256.0f, 88.0f, "%s: %s",
                        i18n_get(STR_NET_WIFI),
                        app->net.wifi_connected ? (app->net.ip_addr[0] ? app->net.ip_addr : "OK") : i18n_get(STR_NET_OFFLINE));

        intraFontSetStyle(font_latin, 0.48f, COL_GRAY, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 256.0f, 114.0f, "%s: %s",
                        i18n_get(STR_NET_NTP),
                        app->net.ntp_synced ? i18n_get(STR_NET_SYNCED) : i18n_get(STR_NET_PENDING));
        intraFontPrintf(font_latin, 256.0f, 134.0f, "%s: %d %s",
                        i18n_get(STR_NET_LIBRARY), app->home_count, i18n_get(STR_NET_ITEMS));

        const char *nmsg = app->net.status_msg;
        if (strstr(nmsg, "Waiting IP")) {
            nmsg = i18n_get(STR_NET_CONNECTING);
        } else if (strstr(nmsg, "loaded")) {
            nmsg = "Spotify API OK";
        }
        intraFontPrintf(font_latin, 256.0f, 154.0f, "%.28s", nmsg);

        intraFontSetStyle(font_latin, 0.44f, COL_MUTED, COL_BLACK, 0.0f, 0);
        intraFontPrintf(font_latin, 256.0f, 182.0f, "%.28s", cspot_player_status());
    }
}

static void draw_settings_screen(const AppState *app) {
    if (font_latin) {
        intraFontSetStyle(font_latin, 0.62f, COL_WHITE, COL_BLACK, 0.0f, 0);
        intraFontPrint(font_latin, 12.0f, 50.0f, i18n_get(STR_SET_TITLE));
    }

    const char *titles[6] = {
        i18n_get(STR_SET_LANG_TITLE),
        i18n_get(STR_SET_DEBUG_TITLE),
        i18n_get(STR_SET_RELOAD_TITLE),
        i18n_get(STR_SET_CACHE_TITLE),
        i18n_get(STR_SET_LOGOUT_TITLE),
        i18n_get(STR_SET_ABOUT_TITLE)
    };
    const char *subs[6] = {
        i18n_get(STR_SET_LANG_VAL),
        app->show_debug ? i18n_get(STR_SET_DEBUG_ON) : i18n_get(STR_SET_DEBUG_OFF),
        i18n_get(STR_SET_RELOAD_SUB),
        i18n_get(STR_SET_CACHE_SUB),
        i18n_get(STR_SET_LOGOUT_SUB),
        i18n_get(STR_SET_ABOUT_SUB)
    };

    const int visible = 5;
    int start = 0;
    if (app->settings_selected >= visible) {
        start = app->settings_selected - visible + 1;
    }

    int row_w = SCR_WIDTH - 32;
    int y = 58;
    for (int i = start; i < 6 && i < start + visible; i++) {
        bool is_sel = (i == app->settings_selected);
        draw_rect(12, y, row_w, 34, is_sel ? COL_SEL_BG : COL_CARD);
        if (is_sel) {
            draw_rect(12, y, 3, 34, COL_GREEN);
        }
        if (font_latin) {
            intraFontSetStyle(font_latin, 0.56f, is_sel ? COL_GREEN : COL_WHITE, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, 22.0f, (float)(y + 14), titles[i]);
            intraFontSetStyle(font_latin, 0.46f, COL_GRAY, COL_BLACK, 0.0f, 0);
            intraFontPrint(font_latin, 22.0f, (float)(y + 28), subs[i]);
        }
        y += 37;
    }
    draw_scrollbar(SCR_WIDTH - 15, 58, visible * 37 - 3, 6, visible, start);
}

void ui_render(const NetState *net) {
    AppState tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.screen = SCREEN_LOGIN;
    tmp.net = *net;
    ui_render_app(&tmp);
}

void ui_render_app(const void *app_ptr) {
    const AppState *app = (const AppState *)app_ptr;
    g_frame++;

    sceGuStart(GU_DIRECT, gu_list);
    sceGuClearColor(COL_BG);
    sceGuClear(GU_COLOR_BUFFER_BIT);

    draw_header(app);

    switch (app->screen) {
        case SCREEN_HOME:
            draw_home_screen(app);
            break;
        case SCREEN_SEARCH:
            draw_search_screen(app);
            break;
        case SCREEN_NOW_PLAYING:
            draw_now_playing(app);
            break;
        case SCREEN_LOGIN:
            draw_login_screen(app);
            break;
        case SCREEN_SETTINGS:
        default:
            draw_settings_screen(app);
            break;
    }

    if (app->loading) {
        static const char *dots[4] = { "", ".", "..", "..." };
        int d = (g_frame / 15) % 4;
        draw_box_border(264, 220, 204, 22, COL_SURFACE, COL_BORDER);
        draw_rect(264, 220, 3, 22, COL_GREEN);
        if (font_latin) {
            intraFontSetStyle(font_latin, 0.48f, COL_GREEN, COL_BLACK, 0.0f, 0);
            intraFontPrintf(font_latin, 274.0f, 235.0f, "%.24s%s",
                            app->loading_msg[0] ? app->loading_msg : i18n_get(STR_LOADING_DOTS), dots[d]);
        }
    }

    /* Rodape fixo com badges padronizados */
    draw_rect(0, 250, SCR_WIDTH, 1, COL_BORDER);
    draw_rect(0, 251, SCR_WIDTH, 21, COL_SURFACE);
    int fx = 12;
    if (app->screen == SCREEN_HOME) {
        fx = draw_badge_hint(fx, 254, "X", app->showing_tracks ? i18n_get(STR_FTR_PLAY) : i18n_get(STR_FTR_OPEN));
        if (app->showing_tracks) {
            fx = draw_badge_hint(fx, 254, "O", i18n_get(STR_FTR_BACK));
        } else {
            fx = draw_badge_hint(fx, 254, "SQR", i18n_get(STR_FTR_FILTER));
        }
        draw_badge_hint(fx, 254, "L / R", i18n_get(STR_FTR_TABS));
    } else if (app->screen == SCREEN_SEARCH) {
        fx = draw_badge_hint(fx, 254, "SQR", i18n_get(STR_FTR_KEYBOARD));
        fx = draw_badge_hint(fx, 254, "X", i18n_get(STR_FTR_PLAY));
        fx = draw_badge_hint(fx, 254, "^ / v", i18n_get(STR_FTR_NAV));
        draw_badge_hint(fx, 254, "L / R", i18n_get(STR_FTR_TABS));
    } else if (app->screen == SCREEN_NOW_PLAYING) {
        fx = draw_badge_hint(fx, 254, "X", i18n_get(STR_FTR_PLAY_PAUSE));
        fx = draw_badge_hint(fx, 254, "< / >", i18n_get(STR_FTR_TRACK));
        fx = draw_badge_hint(fx, 254, "^ / v", i18n_get(STR_FTR_VOL));
        draw_badge_hint(fx, 254, "L / R", i18n_get(STR_FTR_TABS));
    } else if (app->screen == SCREEN_LOGIN) {
        fx = draw_badge_hint(fx, 254, "X", i18n_get(STR_FTR_TEST_HTTPS));
        fx = draw_badge_hint(fx, 254, "TRI", i18n_get(STR_FTR_LOGIN));
        draw_badge_hint(fx, 254, "L / R", i18n_get(STR_FTR_TABS));
    } else {
        fx = draw_badge_hint(fx, 254, "X", i18n_get(STR_FTR_SELECT));
        fx = draw_badge_hint(fx, 254, "^ / v", i18n_get(STR_FTR_NAV));
        draw_badge_hint(fx, 254, "L / R", i18n_get(STR_FTR_TABS));
    }

    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

int ui_run_netconf_dialog(void) {
    pspUtilityNetconfData data;
    memset(&data, 0, sizeof(data));
    data.base.size = sizeof(data);
    data.base.language = PSP_SYSTEMPARAM_LANGUAGE_PORTUGUESE;
    data.base.buttonSwap = PSP_UTILITY_ACCEPT_CROSS;
    data.base.graphicsThread = 17;
    data.base.accessThread = 19;
    data.base.fontThread = 18;
    data.base.soundThread = 16;
    data.action = PSP_NETCONF_ACTION_CONNECTAP;
    data.hotspot = 1;
    data.wifisp = 1;

    int rc = sceUtilityNetconfInitStart(&data);
    if (rc < 0) {
        return rc;
    }

    int running = 1;
    while (running) {
        sceGuStart(GU_DIRECT, gu_list);
        sceGuClearColor(COL_BG);
        sceGuClear(GU_COLOR_BUFFER_BIT);
        sceGuFinish();
        sceGuSync(0, 0);

        int status = sceUtilityNetconfGetStatus();
        switch (status) {
            case PSP_UTILITY_DIALOG_NONE:
                running = 0;
                break;
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilityNetconfUpdate(1);
                break;
            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilityNetconfShutdownStart();
                break;
            case PSP_UTILITY_DIALOG_FINISHED:
            default:
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    return data.base.result;
}

int ui_run_osk(const char *desc_ascii, char *out_utf8, size_t out_cap) {
    if (!out_utf8 || out_cap < 2) {
        return -1;
    }

    static unsigned short s_osk_desc[64];
    static unsigned short s_osk_in[128];
    static unsigned short s_osk_out[128];
    static SceUtilityOskData s_osk_data;
    static SceUtilityOskParams s_osk_params;

    memset(s_osk_desc, 0, sizeof(s_osk_desc));
    memset(s_osk_in, 0, sizeof(s_osk_in));
    memset(s_osk_out, 0, sizeof(s_osk_out));
    memset(&s_osk_data, 0, sizeof(s_osk_data));
    memset(&s_osk_params, 0, sizeof(s_osk_params));

    for (size_t i = 0; desc_ascii && desc_ascii[i] && i < 63; i++) {
        s_osk_desc[i] = (unsigned char)desc_ascii[i];
    }
    for (size_t i = 0; out_utf8[i] && i < 127; i++) {
        s_osk_in[i] = (unsigned char)out_utf8[i];
    }

    s_osk_data.language = PSP_UTILITY_OSK_LANGUAGE_DEFAULT;
    s_osk_data.lines = 1;
    s_osk_data.unk_24 = 1;
    s_osk_data.inputtype = PSP_UTILITY_OSK_INPUTTYPE_ALL;
    s_osk_data.desc = s_osk_desc;
    s_osk_data.intext = s_osk_in;
    s_osk_data.outtextlength = 128;
    s_osk_data.outtext = s_osk_out;
    s_osk_data.outtextlimit = 32;

    s_osk_params.base.size = sizeof(s_osk_params);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &s_osk_params.base.language);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP, &s_osk_params.base.buttonSwap);
    s_osk_params.base.graphicsThread = 17;
    s_osk_params.base.accessThread = 19;
    s_osk_params.base.fontThread = 18;
    s_osk_params.base.soundThread = 16;
    s_osk_params.datacount = 1;
    s_osk_params.data = &s_osk_data;

    sceKernelDcacheWritebackAll();
    if (sceUtilityOskInitStart(&s_osk_params) < 0) {
        return -1;
    }

    int running = 1;
    while (running) {
        sceGuStart(GU_DIRECT, gu_list);
        sceGuClearColor(COL_BG);
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
        sceGuFinish();
        sceGuSync(0, 0);

        switch (sceUtilityOskGetStatus()) {
            case PSP_UTILITY_DIALOG_INIT:
                sceKernelDelayThread(10 * 1000);
                break;
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilityOskUpdate(1);
                break;
            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilityOskShutdownStart();
                break;
            case PSP_UTILITY_DIALOG_FINISHED:
                break;
            case PSP_UTILITY_DIALOG_NONE:
                running = 0;
                break;
            default:
                break;
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    sceGuStart(GU_DIRECT, gu_list);
    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuFinish();
    sceGuSync(0, 0);

    if (s_osk_data.result == PSP_UTILITY_OSK_RESULT_CHANGED ||
        s_osk_data.result == PSP_UTILITY_OSK_RESULT_UNCHANGED) {
        size_t j = 0;
        for (size_t i = 0; i < 128 && s_osk_out[i] != 0 && j + 3 < out_cap; i++) {
            unsigned short c = s_osk_out[i];
            if (c < 0x80) {
                out_utf8[j++] = (char)c;
            } else if (c < 0x800) {
                out_utf8[j++] = (char)(0xC0 | (c >> 6));
                out_utf8[j++] = (char)(0x80 | (c & 0x3F));
            } else {
                out_utf8[j++] = (char)(0xE0 | (c >> 12));
                out_utf8[j++] = (char)(0x80 | ((c >> 6) & 0x3F));
                out_utf8[j++] = (char)(0x80 | (c & 0x3F));
            }
        }
        out_utf8[j] = '\0';
        return 0;
    }

    return -1;
}
