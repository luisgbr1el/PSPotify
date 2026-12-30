#include "spotify_auth.h"
#include "net.h"
#include "storage.h"

#include <pspkernel.h>
#include <cjson/cJSON.h>
#include <curl/curl.h>
#include <mbedtls/sha256.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONFIG_PATH PSPOTIFY_BASE_DIR "/config.json"
#define AUTH_PATH   PSPOTIFY_BASE_DIR "/auth.json"

static int g_listen_sock = -1;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} MemBuf;

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t total = size * nmemb;
    MemBuf *mb = (MemBuf *)userdata;
    if (mb->len + total + 1 > mb->cap) {
        size_t new_cap = (mb->len + total + 1) * 2;
        char *nb = (char *)realloc(mb->data, new_cap);
        if (!nb) {
            return 0;
        }
        mb->data = nb;
        mb->cap = new_cap;
    }
    memcpy(mb->data + mb->len, ptr, total);
    mb->len += total;
    mb->data[mb->len] = '\0';
    return total;
}

static void base64url_encode(const unsigned char *in, size_t in_len, char *out, size_t out_cap) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    size_t j = 0;
    for (size_t i = 0; i < in_len && j + 4 < out_cap; i += 3) {
        unsigned int v = (unsigned int)in[i] << 16;
        if (i + 1 < in_len) v |= (unsigned int)in[i + 1] << 8;
        if (i + 2 < in_len) v |= (unsigned int)in[i + 2];
        out[j++] = tbl[(v >> 18) & 0x3F];
        out[j++] = tbl[(v >> 12) & 0x3F];
        if (i + 1 < in_len) out[j++] = tbl[(v >> 6) & 0x3F];
        if (i + 2 < in_len) out[j++] = tbl[v & 0x3F];
    }
    out[j] = '\0';
}

static void generate_pkce(SpotifyAuth *auth) {
    static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    unsigned int seed = (unsigned int)sceKernelGetSystemTimeLow() ^ (unsigned int)time(NULL);
    srand(seed);
    for (int i = 0; i < 64; i++) {
        auth->code_verifier[i] = chars[rand() % (sizeof(chars) - 1)];
    }
    auth->code_verifier[64] = '\0';

    unsigned char hash[32];
    mbedtls_sha256((const unsigned char *)auth->code_verifier, strlen(auth->code_verifier), hash, 0);
    base64url_encode(hash, sizeof(hash), auth->code_challenge, sizeof(auth->code_challenge));
}

static void load_config(SpotifyAuth *auth) {
    size_t sz = 0;
    char *raw = (char *)storage_read_file(CONFIG_PATH, &sz);
    if (!raw) {
        const char *tpl = "{\n  \"client_id\": \"COLOQUE_SEU_CLIENT_ID_AQUI\"\n}\n";
        storage_write_file(CONFIG_PATH, tpl, strlen(tpl));
        snprintf(auth->status_msg, sizeof(auth->status_msg), "Edite config.json no Memory Stick");
        return;
    }

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        snprintf(auth->status_msg, sizeof(auth->status_msg), "config.json invalido");
        return;
    }

    cJSON *cid = cJSON_GetObjectItemCaseSensitive(root, "client_id");
    if (cJSON_IsString(cid) && cid->valuestring && strlen(cid->valuestring) > 10 &&
        strcmp(cid->valuestring, "COLOQUE_SEU_CLIENT_ID_AQUI") != 0) {
        snprintf(auth->client_id, sizeof(auth->client_id), "%s", cid->valuestring);
        auth->has_client_id = true;
    } else {
        snprintf(auth->status_msg, sizeof(auth->status_msg), "Defina client_id em config.json");
    }
    cJSON_Delete(root);
}

static void save_tokens(const SpotifyAuth *auth) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "access_token", auth->access_token);
    cJSON_AddStringToObject(root, "refresh_token", auth->refresh_token);
    cJSON_AddNumberToObject(root, "expires_at", (double)auth->expires_at);
    char *json = cJSON_Print(root);
    if (json) {
        storage_write_file(AUTH_PATH, json, strlen(json));
        free(json);
    }
    cJSON_Delete(root);
}

static void load_tokens(SpotifyAuth *auth) {
    size_t sz = 0;
    char *raw = (char *)storage_read_file(AUTH_PATH, &sz);
    if (!raw) {
        return;
    }

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        return;
    }

    cJSON *at = cJSON_GetObjectItemCaseSensitive(root, "access_token");
    cJSON *rt = cJSON_GetObjectItemCaseSensitive(root, "refresh_token");
    cJSON *ea = cJSON_GetObjectItemCaseSensitive(root, "expires_at");
    if (cJSON_IsString(at) && at->valuestring) {
        snprintf(auth->access_token, sizeof(auth->access_token), "%s", at->valuestring);
    }
    if (cJSON_IsString(rt) && rt->valuestring && rt->valuestring[0]) {
        snprintf(auth->refresh_token, sizeof(auth->refresh_token), "%s", rt->valuestring);
        auth->authenticated = true;
    }
    if (cJSON_IsNumber(ea)) {
        auth->expires_at = (time_t)ea->valuedouble;
    }
    cJSON_Delete(root);
}

static int exchange_token(SpotifyAuth *auth, const char *post_fields) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        return -1;
    }

    MemBuf mb = { .data = (char *)malloc(2048), .len = 0, .cap = 2048 };
    if (!mb.data) {
        curl_easy_cleanup(curl);
        return -1;
    }
    mb.data[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, "https://accounts.spotify.com/api/token");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PSPotify/0.2 (PSP)");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mb);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || code != 200) {
        snprintf(auth->status_msg, sizeof(auth->status_msg), "Token HTTP error %ld (curl %d)", code, res);
        free(mb.data);
        return -1;
    }

    cJSON *root = cJSON_Parse(mb.data);
    free(mb.data);
    if (!root) {
        return -1;
    }

    cJSON *at = cJSON_GetObjectItemCaseSensitive(root, "access_token");
    cJSON *rt = cJSON_GetObjectItemCaseSensitive(root, "refresh_token");
    cJSON *ei = cJSON_GetObjectItemCaseSensitive(root, "expires_in");

    if (cJSON_IsString(at) && at->valuestring) {
        snprintf(auth->access_token, sizeof(auth->access_token), "%s", at->valuestring);
        if (cJSON_IsString(rt) && rt->valuestring) {
            snprintf(auth->refresh_token, sizeof(auth->refresh_token), "%s", rt->valuestring);
        }
        int expires_in = cJSON_IsNumber(ei) ? ei->valueint : 3600;
        auth->expires_at = net_synced_time() + expires_in - 60;
        auth->authenticated = true;
        save_tokens(auth);
        snprintf(auth->status_msg, sizeof(auth->status_msg), "Login Spotify OK!");
        cJSON_Delete(root);
        return 0;
    }

    cJSON_Delete(root);
    snprintf(auth->status_msg, sizeof(auth->status_msg), "Resposta de token sem access_token");
    return -1;
}

int spotify_auth_init(SpotifyAuth *auth) {
    memset(auth, 0, sizeof(*auth));
    generate_pkce(auth);
    load_config(auth);
    load_tokens(auth);
    if (auth->authenticated) {
        snprintf(auth->status_msg, sizeof(auth->status_msg), "Session loaded from Memory Stick");
    }
    return 0;
}

int spotify_auth_force_refresh(SpotifyAuth *auth) {
    if (!auth->has_client_id || !auth->refresh_token[0]) {
        return -1;
    }
    char body[768];
    snprintf(body, sizeof(body),
             "grant_type=refresh_token&refresh_token=%s&client_id=%s",
             auth->refresh_token, auth->client_id);
    return exchange_token(auth, body);
}

int spotify_auth_ensure_valid(SpotifyAuth *auth) {
    if (!auth->has_client_id || !auth->authenticated) {
        return -1;
    }
    if (auth->access_token[0] && net_synced_time() < auth->expires_at) {
        return 0;
    }
    return spotify_auth_force_refresh(auth);
}

int spotify_auth_start_portal(SpotifyAuth *auth, const char *psp_ip) {
    if (!auth->has_client_id || !psp_ip || !psp_ip[0] || g_listen_sock >= 0) {
        return -1;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return -1;
    }

    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SPOTIFY_AUTH_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(sock, 4) < 0) {
        close(sock);
        return -1;
    }

    g_listen_sock = sock;
    auth->portal_running = true;
    snprintf(auth->status_msg, sizeof(auth->status_msg), "Portal: http://%s:%d/", psp_ip, SPOTIFY_AUTH_PORT);
    return 0;
}

void spotify_auth_stop_portal(SpotifyAuth *auth) {
    if (g_listen_sock >= 0) {
        close(g_listen_sock);
        g_listen_sock = -1;
    }
    auth->portal_running = false;
}

static void url_decode(char *dst, const char *src, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            char hex[3] = { src[i + 1], src[i + 2], '\0' };
            dst[j++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else if (src[i] == '+') {
            dst[j++] = ' ';
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = '\0';
}

void spotify_auth_poll_portal(SpotifyAuth *auth, const char *psp_ip) {
    if (g_listen_sock < 0 || !auth->portal_running) {
        return;
    }
    (void)psp_ip;

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(g_listen_sock, &rfds);
    struct timeval tv = { .tv_sec = 0, .tv_usec = 0 };
    if (select(g_listen_sock + 1, &rfds, NULL, NULL, &tv) <= 0) {
        return;
    }

    struct sockaddr_in cli;
    socklen_t cli_len = sizeof(cli);
    int c = accept(g_listen_sock, (struct sockaddr *)&cli, &cli_len);
    if (c < 0) {
        return;
    }

    struct timeval rcv_tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &rcv_tv, sizeof(rcv_tv));

    char req[1024];
    int n = recv(c, req, sizeof(req) - 1, 0);
    if (n <= 0) {
        close(c);
        return;
    }
    req[n] = '\0';

    if (strncmp(req, "GET /submit?", 12) == 0) {
        char *raw_code = strstr(req, "code=");
        if (raw_code) {
            raw_code += 5;
            char *end = strpbrk(raw_code, " &\r\n");
            if (end) {
                *end = '\0';
            }
            char decoded[512];
            url_decode(decoded, raw_code, sizeof(decoded));

            /* Se o usuario colou a URL inteira http://127.0.0.1:8888/callback?code=XYZ */
            char *inner = strstr(decoded, "code=");
            const char *final_code = inner ? (inner + 5) : decoded;
            char clean_code[512];
            snprintf(clean_code, sizeof(clean_code), "%s", final_code);
            char *amp = strchr(clean_code, '&');
            if (amp) {
                *amp = '\0';
            }

            char body[1024];
            snprintf(body, sizeof(body),
                     "grant_type=authorization_code&code=%s&redirect_uri=http%%3A%%2F%%2F127.0.0.1%%3A8888%%2Fcallback&client_id=%s&code_verifier=%s",
                     clean_code, auth->client_id, auth->code_verifier);

            int ok = (exchange_token(auth, body) == 0);
            const char *resp = ok
                ? "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<h2>PSPotify conectado! Pode fechar esta aba e olhar no PSP.</h2>"
                : "HTTP/1.1 400 Bad Request\r\nContent-Type: text/html\r\n\r\n<h2>Failed to exchange code. Try again.</h2>";
            send(c, resp, strlen(resp), 0);
            if (ok) {
                spotify_auth_stop_portal(auth);
            }
            close(c);
            return;
        }
    }

    char html[2048];
    snprintf(html, sizeof(html),
             "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n\r\n"
             "<!DOCTYPE html><html><body style='font-family:sans-serif;background:#181818;color:#fff;padding:24px'>"
             "<h2 style='color:#1DB954'>PSPotify Login</h2>"
             "<p>1. Clique abaixo para autorizar no Spotify (abre 127.0.0.1 no final):</p>"
             "<p><a target='_blank' style='color:#1DB954;font-size:18px' href='https://accounts.spotify.com/authorize?"
             "client_id=%s&response_type=code&redirect_uri=http%%3A%%2F%%2F127.0.0.1%%3A8888%%2Fcallback"
             "&code_challenge_method=S256&code_challenge=%s"
             "&scope=user-read-private%%20playlist-read-private%%20user-library-read'>"
             "Autorizar no Spotify</a></p>"
             "<p>2. Copie a URL da pagina de retorno (ou o parametro code) e cole aqui:</p>"
             "<form action='/submit' method='GET'>"
             "<input name='code' style='width:90%%;padding:8px' placeholder='http://127.0.0.1:8888/callback?code=...'/>"
             "<br><br><button type='submit' style='padding:10px 20px;background:#1DB954;border:0;color:#000;font-weight:bold'>Conectar PSP</button>"
             "</form></body></html>",
             auth->client_id, auth->code_challenge);
    send(c, html, strlen(html), 0);
    close(c);
}
