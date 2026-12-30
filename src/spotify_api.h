#ifndef PSPOTIFY_SPOTIFY_API_H
#define PSPOTIFY_SPOTIFY_API_H

#include "app.h"

int spotify_api_get_profile(AppState *app);
int spotify_api_load_playlists(AppState *app);
void spotify_api_apply_library_filter(AppState *app);
int spotify_api_load_playlist_tracks(AppState *app, const char *playlist_id);
int spotify_api_load_more_playlist_tracks(AppState *app);
int spotify_api_search_tracks(AppState *app, const char *query);
int spotify_api_play_track(AppState *app, const char *device_id, const char *track_id);
const ImageTexture *spotify_api_fetch_cover(const char *url, const char *cache_key);

#endif /* PSPOTIFY_SPOTIFY_API_H */
