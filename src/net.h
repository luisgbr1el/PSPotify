#ifndef PSPOTIFY_NET_H
#define PSPOTIFY_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

typedef struct {
    bool wifi_connected;
    bool ntp_synced;
    long http_status;
    time_t ntp_offset_sec;
    char ip_addr[32];
    char status_msg[128];
    char response_preview[512];
} NetState;

typedef void (*NetProgressCb)(const NetState *state);

int net_init(NetState *state, NetProgressCb cb);
void net_shutdown(void);
int net_sync_ntp(NetState *state);
int net_test_spotify_https(NetState *state);
time_t net_synced_time(void);

#endif /* PSPOTIFY_NET_H */
