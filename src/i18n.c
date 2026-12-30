#include "i18n.h"
#include "storage.h"

#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static AppLang g_lang = LANG_EN;

static const char *g_strings[2][STR_COUNT] = {
    /* LANG_EN (Default) */
    {
        "Home",
        "Search",
        "Playing",
        "Network",
        "Settings",
        "Wi-Fi",
        "Connecting",
        "Offline",
        "Your Library",
        "Tracks",
        "All",
        "Playlists",
        "Albums",
        "Singles",
        "Filter",
        "items",
        "tracks",
        "No playlists. Press X to load.",
        "Sign in on the Network tab.",
        "Loading...",
        "Search tracks, artists...",
        "Press Square to open the PSP keyboard.",
        "Search Spotify",
        "Searching",
        "No track",
        "No cover",
        "Playing",
        "Paused",
        "Vol",
        "[<]   [X] Play/Pause   [>]",
        "Spotify account",
        "Authenticated",
        "Disconnected",
        "Client ID",
        "config.json OK",
        "Missing",
        "Origin",
        "Memory stick",
        "Waiting",
        "Session active",
        "Network & Status",
        "Wi-Fi",
        "NTP",
        "Synced",
        "Pending",
        "Library",
        "items",
        "Settings",
        "Language",
        "English (Press X to switch)",
        "Player debug info",
        "Enabled (shows cspot status)",
        "Disabled",
        "Reload playlists",
        "Refresh library from Spotify API",
        "Clear cover cache",
        "Free textures from memory",
        "Log out Spotify account",
        "Delete auth.json and cspot_auth.json",
        "About PSPotify",
        "v1.0.0 - Developed by luisgbr1el",
        "Open",
        "Play",
        "Back",
        "Net",
        "Tabs",
        "Keyboard",
        "Nav",
        "Play/Pause",
        "Track",
        "Vol",
        "Test HTTPS",
        "Login",
        "Select",
        "Loading playlists",
        "Opening playlist",
        "Loading track",
        "Loading cover"
    },
    /* LANG_PT */
    {
        "Início",
        "Busca",
        "Tocando",
        "Rede",
        "Ajustes",
        "Wi-Fi",
        "Conectando",
        "Offline",
        "Sua Biblioteca",
        "Faixas",
        "Tudo",
        "Playlists",
        "Álbuns",
        "Singles",
        "Filtro",
        "itens",
        "faixas",
        "Nenhuma playlist. Aperte X para carregar.",
        "Faça login na aba Rede.",
        "Carregando...",
        "Buscar músicas, artistas...",
        "Aperte Quadrado para abrir o teclado.",
        "Buscar no Spotify",
        "Buscando",
        "Nenhuma faixa",
        "Sem capa",
        "Tocando",
        "Pausado",
        "Vol",
        "[<]   [X] Play/Pause   [>]",
        "Conta Spotify",
        "Autenticado",
        "Desconectado",
        "Client ID",
        "config.json OK",
        "Ausente",
        "Origem",
        "Memory stick",
        "Aguardando",
        "Sessão ativa",
        "Rede & Conexão",
        "Wi-Fi",
        "NTP",
        "Sincronizado",
        "Pendente",
        "Biblioteca",
        "itens",
        "Ajustes",
        "Idioma",
        "Português (Aperte X para trocar)",
        "Info de debug no player",
        "Ativado (exibe status cspot)",
        "Desativado",
        "Recarregar playlists",
        "Atualizar biblioteca da API do Spotify",
        "Limpar cache de capas",
        "Liberar texturas em memória",
        "Deslogar conta Spotify",
        "Apagar auth.json e cspot_auth.json",
        "Sobre o PSPotify",
        "v1.0.0 - Desenvolvido por luisgbr1el",
        "Abrir",
        "Tocar",
        "Voltar",
        "Rede",
        "Abas",
        "Teclado",
        "Nav",
        "Tocar/Pausar",
        "Faixa",
        "Vol",
        "Testar HTTPS",
        "Login",
        "Selecionar",
        "Carregando playlists",
        "Abrindo playlist",
        "Carregando faixa",
        "Carregando capa"
    }
};

void i18n_init(void) {
    g_lang = LANG_EN;
    size_t sz = 0;
    char *raw = (char *)storage_read_file(PSPOTIFY_BASE_DIR "/config.json", &sz);
    if (!raw) {
        return;
    }
    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        return;
    }
    cJSON *lang = cJSON_GetObjectItemCaseSensitive(root, "language");
    if (cJSON_IsString(lang) && lang->valuestring) {
        if (strcmp(lang->valuestring, "pt") == 0) {
            g_lang = LANG_PT;
        } else {
            g_lang = LANG_EN;
        }
    }
    cJSON_Delete(root);
}

AppLang i18n_get_lang(void) {
    return g_lang;
}

void i18n_set_lang(AppLang lang) {
    g_lang = (lang == LANG_PT) ? LANG_PT : LANG_EN;
}

void i18n_toggle_and_save(void) {
    g_lang = (g_lang == LANG_EN) ? LANG_PT : LANG_EN;
    const char *code = (g_lang == LANG_PT) ? "pt" : "en";

    size_t sz = 0;
    char *raw = (char *)storage_read_file(PSPOTIFY_BASE_DIR "/config.json", &sz);
    cJSON *root = raw ? cJSON_Parse(raw) : cJSON_CreateObject();
    if (raw) {
        free(raw);
    }
    if (!root) {
        root = cJSON_CreateObject();
    }
    if (cJSON_GetObjectItemCaseSensitive(root, "language")) {
        cJSON_ReplaceItemInObjectCaseSensitive(root, "language", cJSON_CreateString(code));
    } else {
        cJSON_AddStringToObject(root, "language", code);
    }
    char *out = cJSON_Print(root);
    if (out) {
        storage_write_file(PSPOTIFY_BASE_DIR "/config.json", out, strlen(out));
        free(out);
    }
    cJSON_Delete(root);
}

const char *i18n_get(I18nKey key) {
    if (key < 0 || key >= STR_COUNT) {
        return "";
    }
    return g_strings[g_lang][key];
}
