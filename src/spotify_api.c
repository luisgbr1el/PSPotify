#include "spotify_api.h"

#include <cjson/cJSON.h>
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
} ApiBuf;

static size_t api_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t total = size * nmemb;
    ApiBuf *ab = (ApiBuf *)userdata;
    if (ab->len + total + 1 > ab->cap) {
        size_t new_cap = (ab->len + total + 1) * 2;
        if (new_cap > 2 * 1024 * 1024) {
            return 0;
        }
        unsigned char *nb = (unsigned char *)realloc(ab->data, new_cap);
        if (!nb) {
            return 0;
        }
        ab->data = nb;
        ab->cap = new_cap;
    }
    memcpy(ab->data + ab->len, ptr, total);
    ab->len += total;
    ab->data[ab->len] = '\0';
    return total;
}

static char *api_get_json_once(SpotifyAuth *auth, const char *url, long *out_http) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        return NULL;
    }

    ApiBuf ab = { .data = (unsigned char *)malloc(8192), .len = 0, .cap = 8192 };
    if (!ab.data) {
        curl_easy_cleanup(curl);
        return NULL;
    }
    ab.data[0] = '\0';

    char hdr_auth[600];
    snprintf(hdr_auth, sizeof(hdr_auth), "Authorization: Bearer %s", auth->access_token);
    struct curl_slist *headers = curl_slist_append(NULL, hdr_auth);

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.2 (PSP)");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, api_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ab);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    if (out_http) {
        *out_http = code;
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || code != 200) {
        free(ab.data);
        return NULL;
    }
    return (char *)ab.data;
}

static char *api_get_json(SpotifyAuth *auth, const char *url, long *out_http) {
    if (spotify_auth_ensure_valid(auth) != 0) {
        return NULL;
    }
    long code = 0;
    char *res = api_get_json_once(auth, url, &code);
    if (!res && code == 401 && spotify_auth_force_refresh(auth) == 0) {
        res = api_get_json_once(auth, url, &code);
    }
    if (out_http) {
        *out_http = code;
    }
    return res;
}

static void extract_track_cover_url(cJSON *track, char *out_url, size_t cap) {
    out_url[0] = '\0';
    cJSON *album = cJSON_GetObjectItemCaseSensitive(track, "album");
    cJSON *images = album ? cJSON_GetObjectItemCaseSensitive(album, "images") : NULL;
    if (!cJSON_IsArray(images)) {
        return;
    }
    int n = cJSON_GetArraySize(images);
    /* Prefere imagem media (~300x300) se houver */
    int idx = (n >= 2) ? 1 : 0;
    cJSON *img = cJSON_GetArrayItem(images, idx);
    cJSON *url = img ? cJSON_GetObjectItemCaseSensitive(img, "url") : NULL;
    if (cJSON_IsString(url) && url->valuestring) {
        snprintf(out_url, cap, "%s", url->valuestring);
    }
}

int spotify_api_get_profile(AppState *app) {
    long code = 0;
    char *raw = api_get_json(&app->auth, "https://api.spotify.com/v1/me", &code);
    if (!raw) {
        return -1;
    }
    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        return -1;
    }
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    if (cJSON_IsString(id) && id->valuestring) {
        snprintf(app->username, sizeof(app->username), "%s", id->valuestring);
    }
    cJSON_Delete(root);
    return 0;
}

void spotify_api_apply_library_filter(AppState *app) {
    app->home_count = 0;
    app->home_selected = 0;
    app->showing_tracks = false;
    for (int i = 0; i < app->library_count && app->home_count < MAX_LIST_ITEMS; i++) {
        const MediaItem *it = &app->library_items[i];
        bool match = false;
        if (app->library_filter == LIB_FILTER_ALL) {
            match = true;
        } else if (app->library_filter == LIB_FILTER_PLAYLISTS) {
            match = (it->kind == MEDIA_KIND_PLAYLIST);
        } else if (app->library_filter == LIB_FILTER_ALBUMS) {
            match = (it->kind == MEDIA_KIND_ALBUM);
        } else if (app->library_filter == LIB_FILTER_SINGLES) {
            match = (it->kind == MEDIA_KIND_SINGLE);
        }
        if (match) {
            app->home_items[app->home_count++] = *it;
        }
    }
}

int spotify_api_load_playlists(AppState *app) {
    app->library_count = 0;

    /* Fixed item: Liked Songs (/v1/me/tracks) */
    {
        MediaItem *liked = &app->library_items[app->library_count++];
        memset(liked, 0, sizeof(*liked));
        snprintf(liked->title, sizeof(liked->title), "Liked Songs");
        snprintf(liked->subtitle, sizeof(liked->subtitle), "Playlist");
        snprintf(liked->id, sizeof(liked->id), "__LIKED__");
        liked->is_playlist = true;
        liked->kind = MEDIA_KIND_PLAYLIST;
    }

    long code = 0;
    int offset = 0;
    while (app->library_count < MAX_LIST_ITEMS) {
        char url[160];
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/me/playlists?limit=50&offset=%d", offset);
        char *raw = api_get_json(&app->auth, url, &code);
        if (!raw) {
            if (offset == 0) {
                snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Playlists HTTP error %ld", code);
                return -1;
            }
            break;
        }

        cJSON *root = cJSON_Parse(raw);
        free(raw);
        if (!root) {
            break;
        }

        cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
        if (!cJSON_IsArray(items)) {
            cJSON_Delete(root);
            break;
        }

        int got = 0;
        cJSON *pl = NULL;
        cJSON_ArrayForEach(pl, items) {
            got++;
            if (app->library_count >= MAX_LIST_ITEMS || !cJSON_IsObject(pl)) {
                continue;
            }
            cJSON *name = cJSON_GetObjectItemCaseSensitive(pl, "name");
            cJSON *id = cJSON_GetObjectItemCaseSensitive(pl, "id");
            MediaItem *dst = &app->library_items[app->library_count];
            memset(dst, 0, sizeof(*dst));
            snprintf(dst->title, sizeof(dst->title), "%s",
                     cJSON_IsString(name) ? name->valuestring : "Untitled");
            snprintf(dst->subtitle, sizeof(dst->subtitle), "Playlist");
            snprintf(dst->id, sizeof(dst->id), "%s",
                     cJSON_IsString(id) ? id->valuestring : "");
            dst->is_playlist = true;
            dst->kind = MEDIA_KIND_PLAYLIST;
            app->library_count++;
        }

        cJSON *next_url = cJSON_GetObjectItemCaseSensitive(root, "next");
        bool has_next = cJSON_IsString(next_url) && next_url->valuestring && next_url->valuestring[0];
        cJSON_Delete(root);
        if (!has_next || got == 0) {
            break;
        }
        offset += got;
    }

    /* Load saved Albums & Singles (/v1/me/albums) */
    offset = 0;
    while (app->library_count < MAX_LIST_ITEMS) {
        char url[160];
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/me/albums?limit=50&offset=%d", offset);
        char *raw = api_get_json(&app->auth, url, &code);
        if (!raw) {
            break;
        }
        cJSON *root = cJSON_Parse(raw);
        free(raw);
        if (!root) {
            break;
        }
        cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
        if (!cJSON_IsArray(items)) {
            cJSON_Delete(root);
            break;
        }

        int got = 0;
        cJSON *entry = NULL;
        cJSON_ArrayForEach(entry, items) {
            got++;
            if (app->library_count >= MAX_LIST_ITEMS || !cJSON_IsObject(entry)) {
                continue;
            }
            cJSON *alb = cJSON_GetObjectItemCaseSensitive(entry, "album");
            if (!cJSON_IsObject(alb)) {
                continue;
            }
            cJSON *name = cJSON_GetObjectItemCaseSensitive(alb, "name");
            cJSON *id = cJSON_GetObjectItemCaseSensitive(alb, "id");
            cJSON *atype = cJSON_GetObjectItemCaseSensitive(alb, "album_type");
            cJSON *artists = cJSON_GetObjectItemCaseSensitive(alb, "artists");
            cJSON *a0 = cJSON_IsArray(artists) ? cJSON_GetArrayItem(artists, 0) : NULL;
            cJSON *aname = a0 ? cJSON_GetObjectItemCaseSensitive(a0, "name") : NULL;
            cJSON *images = cJSON_GetObjectItemCaseSensitive(alb, "images");

            bool is_single = (cJSON_IsString(atype) && strcmp(atype->valuestring, "single") == 0);
            MediaItem *dst = &app->library_items[app->library_count];
            memset(dst, 0, sizeof(*dst));
            snprintf(dst->title, sizeof(dst->title), "%s",
                     cJSON_IsString(name) ? name->valuestring : "Untitled");
            snprintf(dst->subtitle, sizeof(dst->subtitle), "%s - %s",
                     is_single ? "Single" : "Album",
                     (cJSON_IsString(aname) && aname->valuestring) ? aname->valuestring : "-");
            snprintf(dst->id, sizeof(dst->id), "%s",
                     cJSON_IsString(id) ? id->valuestring : "");
            if (cJSON_IsArray(images)) {
                int n = cJSON_GetArraySize(images);
                int idx = (n >= 2) ? 1 : 0;
                cJSON *img = cJSON_GetArrayItem(images, idx);
                cJSON *iurl = img ? cJSON_GetObjectItemCaseSensitive(img, "url") : NULL;
                if (cJSON_IsString(iurl) && iurl->valuestring) {
                    snprintf(dst->cover_url, sizeof(dst->cover_url), "%s", iurl->valuestring);
                }
            }
            dst->is_playlist = true;
            dst->kind = is_single ? MEDIA_KIND_SINGLE : MEDIA_KIND_ALBUM;
            app->library_count++;
        }

        cJSON *next_url = cJSON_GetObjectItemCaseSensitive(root, "next");
        bool has_next = cJSON_IsString(next_url) && next_url->valuestring && next_url->valuestring[0];
        cJSON_Delete(root);
        if (!has_next || got == 0) {
            break;
        }
        offset += got;
    }

    spotify_api_apply_library_filter(app);
    snprintf(app->net.status_msg, sizeof(app->net.status_msg), "%d library items loaded", app->library_count);
    return 0;
}

static void parse_track_item(cJSON *track, MediaItem *dst) {
    memset(dst, 0, sizeof(*dst));
    cJSON *name = cJSON_GetObjectItemCaseSensitive(track, "name");
    cJSON *id = cJSON_GetObjectItemCaseSensitive(track, "id");
    cJSON *dur = cJSON_GetObjectItemCaseSensitive(track, "duration_ms");
    cJSON *artists = cJSON_GetObjectItemCaseSensitive(track, "artists");
    cJSON *first_artist = cJSON_IsArray(artists) ? cJSON_GetArrayItem(artists, 0) : NULL;
    cJSON *artist_name = first_artist ? cJSON_GetObjectItemCaseSensitive(first_artist, "name") : NULL;
    cJSON *album = cJSON_GetObjectItemCaseSensitive(track, "album");
    cJSON *album_name = album ? cJSON_GetObjectItemCaseSensitive(album, "name") : NULL;

    snprintf(dst->title, sizeof(dst->title), "%s",
             cJSON_IsString(name) ? name->valuestring : "Faixa");
    snprintf(dst->subtitle, sizeof(dst->subtitle), "%s",
             cJSON_IsString(artist_name) ? artist_name->valuestring : "-");
    snprintf(dst->album, sizeof(dst->album), "%s",
             cJSON_IsString(album_name) ? album_name->valuestring : "-");
    snprintf(dst->id, sizeof(dst->id), "%s",
             cJSON_IsString(id) ? id->valuestring : "");
    dst->duration_ms = cJSON_IsNumber(dur) ? dur->valueint : 0;
    dst->is_playlist = false;
    extract_track_cover_url(track, dst->cover_url, sizeof(dst->cover_url));
}

static int load_playlist_tracks_page(AppState *app, const char *playlist_id, int offset, bool append) {
    if (!playlist_id || !playlist_id[0]) {
        return -1;
    }

    bool is_album = (app->current_container_kind == MEDIA_KIND_ALBUM ||
                     app->current_container_kind == MEDIA_KIND_SINGLE);
    char url[384];
    long code = 0;
    char *raw = NULL;
    if (strcmp(playlist_id, "__LIKED__") == 0) {
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/me/tracks?limit=50&offset=%d", offset);
        raw = api_get_json(&app->auth, url, &code);
    } else if (is_album) {
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/albums/%s/tracks?limit=50&offset=%d",
                 playlist_id, offset);
        raw = api_get_json(&app->auth, url, &code);
    } else {
        snprintf(url, sizeof(url),
                 "https://api.spotify.com/v1/playlists/%s/tracks?limit=50&offset=%d&fields=total,items(track(id,name,duration_ms,artists(name),album(name,images)))",
                 playlist_id, offset);
        raw = api_get_json(&app->auth, url, &code);
        if (!raw) {
            snprintf(url, sizeof(url),
                     "https://api.spotify.com/v1/playlists/%s/items?limit=50&offset=%d",
                     playlist_id, offset);
            raw = api_get_json(&app->auth, url, &code);
        }
        if (!raw && offset == 0) {
            snprintf(url, sizeof(url),
                     "https://api.spotify.com/v1/playlists/%s?fields=tracks.total,tracks.items(track(id,name,duration_ms,artists(name),album(name,images)))",
                     playlist_id);
            raw = api_get_json(&app->auth, url, &code);
        }
    }

    if (!raw) {
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Tracks HTTP error %ld", code);
        return -1;
    }

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Tracks JSON error");
        return -1;
    }

    cJSON *total_obj = cJSON_GetObjectItemCaseSensitive(root, "total");
    cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
    if (!cJSON_IsArray(items)) {
        cJSON *tracks_obj = cJSON_GetObjectItemCaseSensitive(root, "tracks");
        if (cJSON_IsObject(tracks_obj)) {
            items = cJSON_GetObjectItemCaseSensitive(tracks_obj, "items");
            if (!total_obj) {
                total_obj = cJSON_GetObjectItemCaseSensitive(tracks_obj, "total");
            }
        }
    }
    if (!cJSON_IsArray(items)) {
        cJSON_Delete(root);
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Tracks missing items");
        return -1;
    }

    if (!append) {
        app->home_count = 0;
        app->home_selected = 0;
        app->home_offset = 0;
        snprintf(app->current_playlist_id, sizeof(app->current_playlist_id), "%s", playlist_id);
    }
    app->showing_tracks = true;
    app->home_total = cJSON_IsNumber(total_obj) ? total_obj->valueint : 0;

    int page_items = 0;
    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, items) {
        page_items++;
        if (app->home_count >= MAX_LIST_ITEMS) {
            continue;
        }
        cJSON *track = is_album ? entry : cJSON_GetObjectItemCaseSensitive(entry, "track");
        if (!is_album && !cJSON_IsObject(track)) {
            track = cJSON_GetObjectItemCaseSensitive(entry, "item");
        }
        if (!cJSON_IsObject(track)) {
            continue;
        }
        parse_track_item(track, &app->home_items[app->home_count]);
        if (is_album) {
            if (!app->home_items[app->home_count].album[0] && app->current_container_title[0]) {
                snprintf(app->home_items[app->home_count].album,
                         sizeof(app->home_items[app->home_count].album), "%s", app->current_container_title);
            }
            if (!app->home_items[app->home_count].cover_url[0] && app->current_container_cover[0]) {
                snprintf(app->home_items[app->home_count].cover_url,
                         sizeof(app->home_items[app->home_count].cover_url), "%s", app->current_container_cover);
            }
        }
        app->home_items[app->home_count].kind = MEDIA_KIND_TRACK;
        app->home_count++;
    }
    app->home_offset += page_items;
    if (app->home_total <= 0 && page_items < 50) {
        app->home_total = app->home_offset;
    }

    cJSON_Delete(root);
    snprintf(app->net.status_msg, sizeof(app->net.status_msg), "%d tracks loaded", app->home_count);
    return 0;
}

int spotify_api_load_playlist_tracks(AppState *app, const char *playlist_id) {
    return load_playlist_tracks_page(app, playlist_id, 0, false);
}

int spotify_api_load_more_playlist_tracks(AppState *app) {
    if (!app->showing_tracks || !app->current_playlist_id[0]) {
        return -1;
    }
    if (app->home_count >= MAX_LIST_ITEMS) {
        return 0;
    }
    if (app->home_total > 0 && app->home_offset >= app->home_total) {
        return 0;
    }
    return load_playlist_tracks_page(app, app->current_playlist_id, app->home_offset, true);
}

int spotify_api_search_tracks(AppState *app, const char *query) {
    if (!query || !query[0]) {
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        return -1;
    }
    char *escaped = curl_easy_escape(curl, query, 0);
    curl_easy_cleanup(curl);
    if (!escaped) {
        return -1;
    }

    char url[320];
    snprintf(url, sizeof(url), "https://api.spotify.com/v1/search?q=%s&type=track&limit=10", escaped);
    curl_free(escaped);

    long code = 0;
    char *raw = api_get_json(&app->auth, url, &code);
    if (!raw) {
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Search HTTP error %ld", code);
        return -1;
    }

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Search JSON error");
        return -1;
    }

    cJSON *tracks = cJSON_GetObjectItemCaseSensitive(root, "tracks");
    cJSON *items = tracks ? cJSON_GetObjectItemCaseSensitive(tracks, "items") : NULL;
    if (!cJSON_IsArray(items)) {
        cJSON_Delete(root);
        snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Search no results");
        return -1;
    }

    app->search_count = 0;
    app->search_selected = 0;
    cJSON *tr = NULL;
    cJSON_ArrayForEach(tr, items) {
        if (app->search_count >= MAX_LIST_ITEMS) {
            break;
        }
        if (!cJSON_IsObject(tr)) {
            continue;
        }
        parse_track_item(tr, &app->search_items[app->search_count]);
        app->search_count++;
    }

    cJSON_Delete(root);
    snprintf(app->net.status_msg, sizeof(app->net.status_msg), "%d results", app->search_count);
    return 0;
}

const ImageTexture *spotify_api_fetch_cover(const char *url, const char *cache_key) {
    if (!url || !url[0] || !cache_key || !cache_key[0]) {
        return NULL;
    }

    const ImageTexture *cached = image_cache_get(cache_key);
    if (cached) {
        return cached;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        return NULL;
    }

    ApiBuf ab = { .data = (unsigned char *)malloc(16384), .len = 0, .cap = 16384 };
    if (!ab.data) {
        curl_easy_cleanup(curl);
        return NULL;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.2 (PSP)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, api_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ab);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);

    const ImageTexture *tex = NULL;
    if (res == CURLE_OK && code == 200 && ab.len > 0) {
        tex = image_cache_put_encoded(cache_key, ab.data, ab.len);
    }

    free(ab.data);
    return tex;
}

int spotify_api_play_track(AppState *app, const char *device_id, const char *track_id) {
    if (!track_id || !track_id[0] || spotify_auth_ensure_valid(&app->auth) != 0) {
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        return -1;
    }

    char url[256];
    if (device_id && device_id[0]) {
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/me/player/play?device_id=%s", device_id);
    } else {
        snprintf(url, sizeof(url), "https://api.spotify.com/v1/me/player/play");
    }

    char body[160];
    snprintf(body, sizeof(body), "{\"uris\":[\"spotify:track:%s\"]}", track_id);

    char hdr_auth[600];
    snprintf(hdr_auth, sizeof(hdr_auth), "Authorization: Bearer %s", app->auth.access_token);
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, hdr_auth);
    headers = curl_slist_append(headers, "Content-Type: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.3 (PSP)");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    snprintf(app->net.status_msg, sizeof(app->net.status_msg), "Play API HTTP %ld", code);
    return (res == CURLE_OK && (code == 200 || code == 202 || code == 204)) ? 0 : -1;
}
