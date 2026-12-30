#ifndef PSPOTIFY_CSPOT_PLAYER_H
#define PSPOTIFY_CSPOT_PLAYER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char track_id[64];
    char title[128];
    char artist[128];
    char album[128];
    char image_url[256];
    int duration_ms;
    int progress_ms;
    bool is_playing;
    bool valid;
} CspotTrackState;

int cspot_player_start(const char *username, const char *access_token, const char *cspot_json);
void cspot_player_stop(void);
int cspot_player_play_track(const char *track_id);
void cspot_player_set_pause(bool paused);
void cspot_player_next(void);
void cspot_player_prev(void);
void cspot_player_set_volume(int percent);
bool cspot_player_is_ready(void);
bool cspot_player_get_track_state(CspotTrackState *out);
bool cspot_player_consume_eof(void);
const char *cspot_player_status(void);
const char *cspot_player_device_id(void);

#ifdef __cplusplus
}
#endif

#endif /* PSPOTIFY_CSPOT_PLAYER_H */
