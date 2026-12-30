#include <pspkernel.h>
#include <pspctrl.h>
#include <psppower.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "cspot_player.h"
#include "i18n.h"
#include "image.h"
#include "net.h"
#include "spotify_api.h"
#include "spotify_auth.h"
#include "storage.h"
#include "ui.h"

PSP_MODULE_INFO("PSPotify", 0, 0, 1);
PSP_HEAP_THRESHOLD_SIZE_KB(1024);
PSP_HEAP_SIZE_KB(-8192);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(1024);

static volatile bool g_running = true;
static AppState g_app;

typedef enum {
    JOB_NONE = 0,
    JOB_LOAD_PLAYLISTS,
    JOB_LOAD_TRACKS,
    JOB_LOAD_MORE_TRACKS,
    JOB_SELECT_TRACK,
    JOB_FETCH_COVER,
    JOB_SEARCH_TRACKS
} AsyncJobType;

static volatile bool g_job_busy = false;
static AsyncJobType g_job_type = JOB_NONE;
static MediaItem g_job_item;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1;
    (void)arg2;
    (void)common;
    g_running = false;
    return 0;
}

static int power_callback(int unknown, int pwrflags, void *common) {
    (void)unknown;
    (void)common;
    if (pwrflags & PSP_POWER_CB_SUSPENDING) {
        g_app.now_playing.is_playing = false;
        cspot_player_set_pause(true);
    }
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    int pcbid = sceKernelCreateCallback("Power Callback", power_callback, NULL);
    if (pcbid >= 0) {
        scePowerRegisterCallback(0, pcbid);
    }
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, 0);
    }
}

static void on_net_progress(const NetState *net) {
    g_app.net = *net;
    ui_render_app(&g_app);
}

static void start_native_audio_engine(void) {
    size_t sz = 0;
    char *cspot_json = (char *)storage_read_file(PSPOTIFY_BASE_DIR "/cspot_auth.json", &sz);
    cspot_player_start(g_app.username, g_app.auth.access_token, cspot_json);
    if (cspot_json) {
        free(cspot_json);
    }
}

static int async_job_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;

    if (g_job_type == JOB_LOAD_PLAYLISTS) {
        spotify_api_load_playlists(&g_app);
    } else if (g_job_type == JOB_LOAD_TRACKS) {
        g_app.current_container_kind = g_job_item.kind;
        snprintf(g_app.current_container_title, sizeof(g_app.current_container_title), "%s", g_job_item.title);
        snprintf(g_app.current_container_cover, sizeof(g_app.current_container_cover), "%s", g_job_item.cover_url);
        spotify_api_load_playlist_tracks(&g_app, g_job_item.id);
    } else if (g_job_type == JOB_LOAD_MORE_TRACKS) {
        spotify_api_load_more_playlist_tracks(&g_app);
    } else if (g_job_type == JOB_SELECT_TRACK) {
        snprintf(g_app.now_playing.title, sizeof(g_app.now_playing.title), "%s", g_job_item.title);
        snprintf(g_app.now_playing.artist, sizeof(g_app.now_playing.artist), "%s", g_job_item.subtitle);
        snprintf(g_app.now_playing.album, sizeof(g_app.now_playing.album), "%s", g_job_item.album);
        snprintf(g_app.now_playing.track_id, sizeof(g_app.now_playing.track_id), "%s", g_job_item.id);
        g_app.now_playing.duration_ms = g_job_item.duration_ms;
        g_app.now_playing.progress_ms = 0;
        g_app.now_playing.is_playing = true;
        g_app.screen = SCREEN_NOW_PLAYING;

        g_app.now_playing.cover_tex = spotify_api_fetch_cover(g_job_item.cover_url, g_job_item.id);
        start_native_audio_engine();

        for (int wait_ms = 0; wait_ms < 8000 && !cspot_player_is_ready(); wait_ms += 100) {
            sceKernelDelayThread(100 * 1000);
        }
        if (cspot_player_is_ready()) {
            for (int tries = 0; tries < 3; tries++) {
                if (spotify_api_play_track(&g_app, cspot_player_device_id(), g_job_item.id) == 0) {
                    break;
                }
                sceKernelDelayThread(1500 * 1000);
            }
        }
    } else if (g_job_type == JOB_FETCH_COVER) {
        const ImageTexture *tex = spotify_api_fetch_cover(g_job_item.cover_url, g_job_item.id);
        if (tex) {
            g_app.now_playing.cover_tex = tex;
        }
    } else if (g_job_type == JOB_SEARCH_TRACKS) {
        spotify_api_search_tracks(&g_app, g_app.search_query);
    }

    g_app.loading = false;
    g_app.loading_msg[0] = '\0';
    g_job_busy = false;
    sceKernelExitDeleteThread(0);
    return 0;
}

static void launch_job(AsyncJobType type, const MediaItem *item, const char *msg) {
    if (g_job_busy) {
        return;
    }
    g_job_busy = true;
    g_job_type = type;
    if (item) {
        g_job_item = *item;
    }
    g_app.loading = true;
    snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "%s", msg);

    SceUID thid = sceKernelCreateThread("api_worker", async_job_thread, 0x19, 64 * 1024, PSP_THREAD_ATTR_USER, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    } else {
        g_app.loading = false;
        g_job_busy = false;
    }
}

static void set_queue_and_play(const MediaItem *list, int count, int index) {
    if (!list || count <= 0 || index < 0 || index >= count) return;
    int n = count > MAX_LIST_ITEMS ? MAX_LIST_ITEMS : count;
    memcpy(g_app.queue_items, list, (size_t)n * sizeof(MediaItem));
    g_app.queue_count = n;
    g_app.queue_index = index;
    launch_job(JOB_SELECT_TRACK, &g_app.queue_items[index], i18n_get(STR_JOB_LOAD_TRACK));
}

static void play_queue_index(int index) {
    if (g_app.queue_count <= 0) return;
    if (index < 0) index = 0;
    if (index >= g_app.queue_count) return;
    g_app.queue_index = index;
    launch_job(JOB_SELECT_TRACK, &g_app.queue_items[index], i18n_get(STR_JOB_LOAD_TRACK));
}

int main(void) {
    setup_callbacks();
    storage_init();
    i18n_init();
    image_cache_init();
    ui_init();

    memset(&g_app, 0, sizeof(g_app));
    g_app.screen = SCREEN_LOGIN;
    g_app.now_playing.volume = 80;
    g_app.loading = true;
    snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "Connecting Wi-Fi");
    spotify_auth_init(&g_app.auth);
    ui_render_app(&g_app);

    if (net_init(&g_app.net, on_net_progress) == 0) {
        snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "Syncing NTP");
        ui_render_app(&g_app);
        net_sync_ntp(&g_app.net);
        ui_render_app(&g_app);

        if (g_app.auth.authenticated) {
            snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "Validating token");
            ui_render_app(&g_app);
            if (spotify_auth_ensure_valid(&g_app.auth) == 0) {
                snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "Loading profile");
                ui_render_app(&g_app);
                spotify_api_get_profile(&g_app);

                snprintf(g_app.loading_msg, sizeof(g_app.loading_msg), "%s", i18n_get(STR_JOB_LOAD_PLAYLISTS));
                ui_render_app(&g_app);
                spotify_api_load_playlists(&g_app);
                start_native_audio_engine();
                g_app.screen = SCREEN_HOME;
            }
        } else if (g_app.auth.has_client_id) {
            spotify_auth_start_portal(&g_app.auth, g_app.net.ip_addr);
        }
    }

    g_app.loading = false;
    g_app.loading_msg[0] = '\0';

    SceCtrlData pad;
    unsigned int prev_buttons = 0;
    bool prev_auth = g_app.auth.authenticated;
    char last_cspot_id[64] = "";
    u64 last_tick = sceKernelGetSystemTimeWide();

    while (g_running) {
        u64 now_tick = sceKernelGetSystemTimeWide();
        int dt_ms = (int)((now_tick - last_tick) / 1000ULL);
        last_tick = now_tick;
        if (dt_ms < 0 || dt_ms > 500) dt_ms = 16;

        CspotTrackState ts;
        if (cspot_player_get_track_state(&ts)) {
            g_app.now_playing.is_playing = ts.is_playing;
            if (strcmp(ts.track_id, last_cspot_id) != 0) {
                snprintf(last_cspot_id, sizeof(last_cspot_id), "%s", ts.track_id);
                bool same_title = (g_app.now_playing.title[0] &&
                                   strcmp(g_app.now_playing.title, ts.title) == 0);
                snprintf(g_app.now_playing.title, sizeof(g_app.now_playing.title), "%s", ts.title);
                snprintf(g_app.now_playing.artist, sizeof(g_app.now_playing.artist), "%s", ts.artist);
                snprintf(g_app.now_playing.album, sizeof(g_app.now_playing.album), "%s", ts.album);
                g_app.now_playing.duration_ms = ts.duration_ms;
                g_app.now_playing.progress_ms = ts.progress_ms;

                const ImageTexture *cached = image_cache_get(ts.track_id);
                if (cached) {
                    g_app.now_playing.cover_tex = cached;
                } else if (!same_title || !g_app.now_playing.cover_tex) {
                    g_app.now_playing.cover_tex = NULL;
                    if (ts.image_url[0] && !g_job_busy) {
                        MediaItem cov;
                        memset(&cov, 0, sizeof(cov));
                        snprintf(cov.id, sizeof(cov.id), "%s", ts.track_id);
                        snprintf(cov.cover_url, sizeof(cov.cover_url), "%s", ts.image_url);
                        launch_job(JOB_FETCH_COVER, &cov, i18n_get(STR_JOB_LOAD_COVER));
                    }
                }
                } else if (g_app.now_playing.is_playing && g_app.now_playing.duration_ms > 0) {
                g_app.now_playing.progress_ms += dt_ms;
                if (g_app.now_playing.progress_ms > g_app.now_playing.duration_ms) {
                    g_app.now_playing.progress_ms = g_app.now_playing.duration_ms;
                }
            }
        }

        if (cspot_player_consume_eof() && !g_job_busy && g_app.queue_index + 1 < g_app.queue_count) {
            play_queue_index(g_app.queue_index + 1);
        }

        if (g_app.auth.portal_running) {
            spotify_auth_poll_portal(&g_app.auth, g_app.net.ip_addr);
            if (!prev_auth && g_app.auth.authenticated) {
                prev_auth = true;
                launch_job(JOB_LOAD_PLAYLISTS, NULL, i18n_get(STR_JOB_LOAD_PLAYLISTS));
                g_app.screen = SCREEN_HOME;
            }
        }

        sceCtrlReadBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~prev_buttons;
        prev_buttons = pad.Buttons;

        if (pressed & PSP_CTRL_RTRIGGER) {
            g_app.screen = (ScreenId)((g_app.screen + 1) % SCREEN_COUNT);
        } else if (pressed & PSP_CTRL_LTRIGGER) {
            g_app.screen = (ScreenId)((g_app.screen + SCREEN_COUNT - 1) % SCREEN_COUNT);
        } else if (pressed & PSP_CTRL_TRIANGLE) {
            if (g_app.screen == SCREEN_LOGIN && !g_app.auth.authenticated &&
                g_app.auth.has_client_id && !g_app.auth.portal_running) {
                spotify_auth_start_portal(&g_app.auth, g_app.net.ip_addr);
            } else {
                g_app.screen = (g_app.screen == SCREEN_LOGIN) ? SCREEN_HOME : SCREEN_LOGIN;
            }
        }

        if (g_app.screen == SCREEN_HOME && !g_job_busy) {
            if ((pressed & PSP_CTRL_DOWN) && g_app.home_selected + 1 < g_app.home_count) {
                g_app.home_selected++;
                if (g_app.showing_tracks &&
                    g_app.home_selected >= g_app.home_count - 3 &&
                    (g_app.home_total == 0 || g_app.home_offset < g_app.home_total) &&
                    g_app.home_count < MAX_LIST_ITEMS) {
                    launch_job(JOB_LOAD_MORE_TRACKS, NULL, i18n_get(STR_LOADING_DOTS));
                }
            } else if ((pressed & PSP_CTRL_UP) && g_app.home_selected > 0) {
                g_app.home_selected--;
            } else if ((pressed & PSP_CTRL_SQUARE) && !g_app.showing_tracks) {
                g_app.library_filter = (LibraryFilter)((g_app.library_filter + 1) % LIB_FILTER_COUNT);
                spotify_api_apply_library_filter(&g_app);
            } else if ((pressed & PSP_CTRL_CIRCLE) && g_app.showing_tracks) {
                spotify_api_apply_library_filter(&g_app);
            } else if (pressed & PSP_CTRL_CROSS) {
                if (g_app.home_count == 0 && g_app.auth.authenticated) {
                    launch_job(JOB_LOAD_PLAYLISTS, NULL, i18n_get(STR_JOB_LOAD_PLAYLISTS));
                } else if (g_app.home_count > 0) {
                    MediaItem *it = &g_app.home_items[g_app.home_selected];
                    if (it->is_playlist) {
                        launch_job(JOB_LOAD_TRACKS, it, i18n_get(STR_JOB_OPEN_PLAYLIST));
                    } else {
                        set_queue_and_play(g_app.home_items, g_app.home_count, g_app.home_selected);
                    }
                }
            }
        } else if (g_app.screen == SCREEN_SEARCH) {
            if ((pressed & PSP_CTRL_DOWN) && g_app.search_selected + 1 < g_app.search_count) {
                g_app.search_selected++;
            } else if ((pressed & PSP_CTRL_UP) && g_app.search_selected > 0) {
                g_app.search_selected--;
            } else if (((pressed & PSP_CTRL_SQUARE) ||
                        ((pressed & PSP_CTRL_CROSS) && g_app.search_count == 0)) && !g_job_busy) {
                if (ui_run_osk(i18n_get(STR_SEARCH_OSK_TITLE), g_app.search_query, sizeof(g_app.search_query)) == 0 &&
                    g_app.search_query[0]) {
                    launch_job(JOB_SEARCH_TRACKS, NULL, i18n_get(STR_SEARCH_LOADING));
                }
            } else if ((pressed & PSP_CTRL_CROSS) && g_app.search_count > 0 && !g_job_busy) {
                set_queue_and_play(g_app.search_items, g_app.search_count, g_app.search_selected);
            }
        } else if (g_app.screen == SCREEN_NOW_PLAYING) {
            if (pressed & PSP_CTRL_CROSS) {
                g_app.now_playing.is_playing = !g_app.now_playing.is_playing;
                cspot_player_set_pause(!g_app.now_playing.is_playing);
            } else if ((pressed & PSP_CTRL_RIGHT) && !g_job_busy) {
                if (g_app.queue_index + 1 < g_app.queue_count) {
                    play_queue_index(g_app.queue_index + 1);
                } else {
                    cspot_player_next();
                }
            } else if ((pressed & PSP_CTRL_LEFT) && !g_job_busy) {
                if (g_app.now_playing.progress_ms > 3000 && g_app.queue_count > 0) {
                    play_queue_index(g_app.queue_index);
                } else if (g_app.queue_index > 0) {
                    play_queue_index(g_app.queue_index - 1);
                } else {
                    cspot_player_prev();
                }
            } else if (pressed & PSP_CTRL_UP) {
                g_app.now_playing.volume += 5;
                if (g_app.now_playing.volume > 100) g_app.now_playing.volume = 100;
                cspot_player_set_volume(g_app.now_playing.volume);
            } else if (pressed & PSP_CTRL_DOWN) {
                g_app.now_playing.volume -= 5;
                if (g_app.now_playing.volume < 0) g_app.now_playing.volume = 0;
                cspot_player_set_volume(g_app.now_playing.volume);
            }
        } else if (g_app.screen == SCREEN_LOGIN) {
            if (pressed & PSP_CTRL_CROSS) {
                if (!g_app.auth.authenticated && g_app.auth.has_client_id && !g_app.auth.portal_running) {
                    spotify_auth_start_portal(&g_app.auth, g_app.net.ip_addr);
                } else {
                    net_test_spotify_https(&g_app.net);
                }
            }
        } else if (g_app.screen == SCREEN_SETTINGS) {
            if ((pressed & PSP_CTRL_DOWN) && g_app.settings_selected < 5) {
                g_app.settings_selected++;
            } else if ((pressed & PSP_CTRL_UP) && g_app.settings_selected > 0) {
                g_app.settings_selected--;
            } else if (pressed & PSP_CTRL_CROSS) {
                if (g_app.settings_selected == 0) {
                    i18n_toggle_and_save();
                } else if (g_app.settings_selected == 1) {
                    g_app.show_debug = !g_app.show_debug;
                } else if (g_app.settings_selected == 2 && !g_job_busy && g_app.auth.authenticated) {
                    launch_job(JOB_LOAD_PLAYLISTS, NULL, i18n_get(STR_JOB_LOAD_PLAYLISTS));
                    g_app.screen = SCREEN_HOME;
                } else if (g_app.settings_selected == 3) {
                    g_app.now_playing.cover_tex = NULL;
                    image_cache_shutdown();
                    image_cache_init();
                } else if (g_app.settings_selected == 4) {
                    cspot_player_stop();
                    sceIoRemove(PSPOTIFY_BASE_DIR "/auth.json");
                    sceIoRemove(PSPOTIFY_BASE_DIR "/cspot_auth.json");
                    g_app.auth.authenticated = false;
                    snprintf(g_app.auth.status_msg, sizeof(g_app.auth.status_msg), "Logged out");
                    g_app.home_count = 0;
                    g_app.screen = SCREEN_LOGIN;
                }
            }
        }

        ui_render_app(&g_app);
    }

    cspot_player_stop();
    spotify_auth_stop_portal(&g_app.auth);
    net_shutdown();
    image_cache_shutdown();
    ui_shutdown();
    sceKernelExitGame();
    return 0;
}
