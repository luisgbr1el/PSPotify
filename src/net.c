#include "net.h"
#include "ui.h"

#include <pspkernel.h>
#include <pspsdk.h>
#include <psputility.h>
#include <pspwlan.h>
#include <pspnet.h>
#include <pspnet_inet.h>
#include <pspnet_apctl.h>
#include <pspnet_resolver.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

#define NTP_TIMESTAMP_DELTA 2208988800ULL

static time_t g_ntp_offset_sec = 0;

time_t net_synced_time(void) {
    return time(NULL) + g_ntp_offset_sec;
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} CurlBuf;

static size_t write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t total = size * nmemb;
    CurlBuf *cb = (CurlBuf *)userp;
    if (cb->len >= cb->cap - 1) {
        return total;
    }
    size_t avail = (cb->cap - 1) - cb->len;
    size_t to_copy = total < avail ? total : avail;
    memcpy(cb->buf + cb->len, contents, to_copy);
    cb->len += to_copy;
    cb->buf[cb->len] = '\0';
    return total;
}

static void notify(NetProgressCb cb, const NetState *state) {
    if (cb) {
        cb(state);
    }
}

int net_init(NetState *state, NetProgressCb cb) {
    memset(state, 0, sizeof(*state));

    if (sceWlanGetSwitchState() == 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "WLAN switch desligado! Ligue a chave Wi-Fi.");
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "1/6 Load NET_COMMON...");
    notify(cb, state);

    int rc = sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON);
    if (rc < 0 && (unsigned int)rc != 0x80110802) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error load NET_COMMON: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "2/6 Load NET_INET...");
    notify(cb, state);

    rc = sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
    if (rc < 0 && (unsigned int)rc != 0x80110802) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error load NET_INET: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "3/6 sceNetInit...");
    notify(cb, state);

    rc = sceNetInit(128 * 1024, 42, 4 * 1024, 42, 4 * 1024);
    if (rc < 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error sceNetInit: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "4/6 sceNetInetInit...");
    notify(cb, state);

    rc = sceNetInetInit();
    if (rc < 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error sceNetInetInit: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "5/6 sceNetResolverInit...");
    notify(cb, state);

    rc = sceNetResolverInit();
    if (rc < 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error sceNetResolverInit: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "6/6 sceNetApctlInit...");
    notify(cb, state);

    rc = sceNetApctlInit(0x8000, 48);
    if (rc < 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Error sceNetApctlInit: 0x%08X", rc);
        notify(cb, state);
        return -1;
    }

    int connected_slot = 0;
    int last_err = 0;
    for (int slot = 1; slot <= 10; slot++) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Tentando perfil Wi-Fi %d...", slot);
        notify(cb, state);
        rc = sceNetApctlConnect(slot);
        if (rc == 0) {
            connected_slot = slot;
            break;
        }
        last_err = rc;
    }

    if (connected_slot == 0) {
        snprintf(state->status_msg, sizeof(state->status_msg),
                 "Perfis 1-10 vazios (0x%08X). Abrindo dialog Wi-Fi...", last_err);
        notify(cb, state);
        ui_run_netconf_dialog();

        int ap_state = 0;
        if (sceNetApctlGetState(&ap_state) >= 0 && ap_state == PSP_NET_APCTL_STATE_GOT_IP) {
            union SceNetApctlInfo info;
            if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_IP, &info) >= 0) {
                snprintf(state->ip_addr, sizeof(state->ip_addr), "%s", info.ip);
            }
            state->wifi_connected = true;
            snprintf(state->status_msg, sizeof(state->status_msg), "Wi-Fi conectado (%s)", state->ip_addr);
            notify(cb, state);
            curl_global_init(CURL_GLOBAL_DEFAULT);
            return 0;
        }

        snprintf(state->status_msg, sizeof(state->status_msg), "Wi-Fi nao conectado (estado %d)", ap_state);
        notify(cb, state);
        return -1;
    }

    int ap_state = 0;
    for (int i = 0; i < 150; i++) {
        rc = sceNetApctlGetState(&ap_state);
        if (rc < 0) {
            break;
        }
        if (ap_state == PSP_NET_APCTL_STATE_GOT_IP) {
            union SceNetApctlInfo info;
            if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_IP, &info) >= 0) {
                snprintf(state->ip_addr, sizeof(state->ip_addr), "%s", info.ip);
            }
            state->wifi_connected = true;
            snprintf(state->status_msg, sizeof(state->status_msg), "Wi-Fi conectado (%s)", state->ip_addr);
            notify(cb, state);
            curl_global_init(CURL_GLOBAL_DEFAULT);
            return 0;
        }
        if (i % 10 == 0) {
            snprintf(state->status_msg, sizeof(state->status_msg), "Waiting IP... (state %d, %d/15)", ap_state, i / 10);
            notify(cb, state);
        }
        sceKernelDelayThread(100 * 1000);
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "Timeout no perfil %d (estado %d). Abrindo dialog...", connected_slot, ap_state);
    notify(cb, state);
    sceNetApctlDisconnect();
    ui_run_netconf_dialog();

    if (sceNetApctlGetState(&ap_state) >= 0 && ap_state == PSP_NET_APCTL_STATE_GOT_IP) {
        union SceNetApctlInfo info;
        if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_IP, &info) >= 0) {
            snprintf(state->ip_addr, sizeof(state->ip_addr), "%s", info.ip);
        }
        state->wifi_connected = true;
        snprintf(state->status_msg, sizeof(state->status_msg), "Wi-Fi conectado (%s)", state->ip_addr);
        notify(cb, state);
        curl_global_init(CURL_GLOBAL_DEFAULT);
        return 0;
    }

    snprintf(state->status_msg, sizeof(state->status_msg), "Wi-Fi nao conectado (estado %d)", ap_state);
    notify(cb, state);
    return -1;
}

void net_shutdown(void) {
    curl_global_cleanup();
    sceNetApctlDisconnect();
    sceNetApctlTerm();
    sceNetResolverTerm();
    sceNetInetTerm();
    sceNetTerm();
    sceUtilityUnloadNetModule(PSP_NET_MODULE_INET);
    sceUtilityUnloadNetModule(PSP_NET_MODULE_COMMON);
}

int net_sync_ntp(NetState *state) {
    if (!state->wifi_connected) {
        return -1;
    }

    struct hostent *he = gethostbyname("pool.ntp.org");
    if (!he || !he->h_addr_list[0]) {
        snprintf(state->status_msg, sizeof(state->status_msg), "NTP: failed to resolve pool.ntp.org");
        return -1;
    }

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "NTP: socket error");
        return -1;
    }

    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(123);
    memcpy(&addr.sin_addr, he->h_addr_list[0], sizeof(addr.sin_addr));

    unsigned char pkt[48];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x1B; /* LI = 0, VN = 3, Mode = 3 (Client) */

    if (sendto(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        snprintf(state->status_msg, sizeof(state->status_msg), "NTP: failed to send packet");
        return -1;
    }

    socklen_t addr_len = sizeof(addr);
    int n = recvfrom(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&addr, &addr_len);
    close(sock);

    if (n < 48) {
        snprintf(state->status_msg, sizeof(state->status_msg), "NTP: resposta invalida (%d bytes)", n);
        return -1;
    }

    unsigned long secs_since_1900 = ((unsigned long)pkt[40] << 24) |
                                    ((unsigned long)pkt[41] << 16) |
                                    ((unsigned long)pkt[42] << 8)  |
                                    ((unsigned long)pkt[43]);

    if (secs_since_1900 > NTP_TIMESTAMP_DELTA) {
        time_t ntp_time = (time_t)(secs_since_1900 - NTP_TIMESTAMP_DELTA);
        time_t sys_time = time(NULL);
        state->ntp_offset_sec = ntp_time - sys_time;
        g_ntp_offset_sec = state->ntp_offset_sec;
        state->ntp_synced = true;
        snprintf(state->status_msg, sizeof(state->status_msg), "NTP sincronizado");
        return 0;
    }

    return -1;
}

int net_test_spotify_https(NetState *state) {
    if (!state->wifi_connected) {
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(state->status_msg, sizeof(state->status_msg), "cURL: init failed");
        return -1;
    }

    CurlBuf cb = {
        .buf = state->response_preview,
        .len = 0,
        .cap = sizeof(state->response_preview)
    };
    state->response_preview[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, "https://api.spotify.com/v1/me");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.1 (PSP)");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &cb);
    /* Para PoC inicial sem bundle CA em ms0:; na Fase 2 embutiremos o CA root do Spotify */
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &state->http_status);
        snprintf(state->status_msg, sizeof(state->status_msg),
                 "HTTPS OK! Spotify respondeu HTTP %ld", state->http_status);
    } else {
        snprintf(state->status_msg, sizeof(state->status_msg),
                 "cURL HTTPS error (%d): %s", res, curl_easy_strerror(res));
    }

    curl_easy_cleanup(curl);
    return (res == CURLE_OK) ? 0 : -1;
}
