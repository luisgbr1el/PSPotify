#ifndef PSPOTIFY_APP_H
#define PSPOTIFY_APP_H

#include <stdbool.h>
#include "net.h"
#include "image.h"
#include "spotify_auth.h"

#define MAX_LIST_ITEMS 200

typedef enum {
    SCREEN_HOME = 0,
    SCREEN_SEARCH,
    SCREEN_NOW_PLAYING,
    SCREEN_LOGIN,
    SCREEN_SETTINGS,
    SCREEN_COUNT
} ScreenId;

typedef enum {
    MEDIA_KIND_PLAYLIST = 0,
    MEDIA_KIND_ALBUM,
    MEDIA_KIND_SINGLE,
    MEDIA_KIND_TRACK
} MediaKind;

typedef enum {
    LIB_FILTER_ALL = 0,
    LIB_FILTER_PLAYLISTS,
    LIB_FILTER_ALBUMS,
    LIB_FILTER_SINGLES,
    LIB_FILTER_COUNT
} LibraryFilter;

typedef struct {
    char title[64];
    char subtitle[64];
    char album[64];
    char id[64];
    char cover_url[192];
    int duration_ms;
    bool is_playlist;
    MediaKind kind;
} MediaItem;

typedef struct {
    char title[128];
    char artist[128];
    char album[128];
    char track_id[64];
    int duration_ms;
    int progress_ms;
    int volume;
    bool is_playing;
    const ImageTexture *cover_tex;
} NowPlayingState;

typedef struct {
    ScreenId screen;
    NetState net;
    SpotifyAuth auth;
    char username[64];

    MediaItem library_items[MAX_LIST_ITEMS];
    int library_count;
    LibraryFilter library_filter;

    MediaItem home_items[MAX_LIST_ITEMS];
    int home_count;
    int home_selected;
    int home_offset;
    int home_total;
    char current_playlist_id[64];
    MediaKind current_container_kind;
    char current_container_cover[192];
    char current_container_title[64];
    bool showing_tracks;

    char search_query[128];
    MediaItem search_items[MAX_LIST_ITEMS];
    int search_count;
    int search_selected;

    MediaItem queue_items[MAX_LIST_ITEMS];
    int queue_count;
    int queue_index;

    NowPlayingState now_playing;

    int settings_selected;
    bool show_debug;

    bool loading;
    char loading_msg[64];
} AppState;

#endif /* PSPOTIFY_APP_H */
