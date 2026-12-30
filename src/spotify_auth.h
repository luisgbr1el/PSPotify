#ifndef PSPOTIFY_SPOTIFY_AUTH_H
#define PSPOTIFY_SPOTIFY_AUTH_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#define SPOTIFY_REDIRECT_URI "http://127.0.0.1:8888/callback"
#define SPOTIFY_AUTH_PORT    8888

typedef struct {
    char client_id[96];
    char access_token[512];
    char refresh_token[512];
    time_t expires_at;
    char code_verifier[96];
    char code_challenge[96];
    bool has_client_id;
    bool authenticated;
    bool portal_running;
    char status_msg[128];
} SpotifyAuth;

int spotify_auth_init(SpotifyAuth *auth);
int spotify_auth_ensure_valid(SpotifyAuth *auth);
int spotify_auth_force_refresh(SpotifyAuth *auth);
int spotify_auth_start_portal(SpotifyAuth *auth, const char *psp_ip);
void spotify_auth_stop_portal(SpotifyAuth *auth);
void spotify_auth_poll_portal(SpotifyAuth *auth, const char *psp_ip);

#endif /* PSPOTIFY_SPOTIFY_AUTH_H */
