#include "image.h"

#include <pspgu.h>
#include <pspkernel.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include <stb_image.h>

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>

#define IMAGE_CACHE_SLOTS 4

static ImageTexture g_cache[IMAGE_CACHE_SLOTS];
static unsigned int g_tick = 0;

typedef struct {
    float u, v;
    unsigned int color;
    float x, y, z;
} TexVertex;

void image_cache_init(void) {
    memset(g_cache, 0, sizeof(g_cache));
    g_tick = 0;
}

void image_cache_shutdown(void) {
    for (int i = 0; i < IMAGE_CACHE_SLOTS; i++) {
        if (g_cache[i].pixels) {
            free(g_cache[i].pixels);
            g_cache[i].pixels = NULL;
        }
        g_cache[i].valid = false;
    }
}

const ImageTexture *image_cache_get(const char *key) {
    if (!key || !key[0]) {
        return NULL;
    }
    for (int i = 0; i < IMAGE_CACHE_SLOTS; i++) {
        if (g_cache[i].valid && strcmp(g_cache[i].key, key) == 0) {
            g_cache[i].last_used = ++g_tick;
            return &g_cache[i];
        }
    }
    return NULL;
}

const ImageTexture *image_cache_put_encoded(const char *key, const unsigned char *data, size_t len) {
    if (!key || !data || len == 0) {
        return NULL;
    }

    const ImageTexture *existing = image_cache_get(key);
    if (existing) {
        return existing;
    }

    int w = 0, h = 0, comp = 0;
    unsigned char *decoded = stbi_load_from_memory(data, (int)len, &w, &h, &comp, 4);
    if (!decoded) {
        return NULL;
    }

    int slot = 0;
    for (int i = 0; i < IMAGE_CACHE_SLOTS; i++) {
        if (!g_cache[i].valid) {
            slot = i;
            break;
        }
        if (g_cache[i].last_used < g_cache[slot].last_used) {
            slot = i;
        }
    }

    if (!g_cache[slot].pixels) {
        g_cache[slot].pixels = (unsigned int *)memalign(16, COVER_TEX_SIZE * COVER_TEX_SIZE * 4);
        if (!g_cache[slot].pixels) {
            stbi_image_free(decoded);
            return NULL;
        }
    }

    stbir_resize_uint8_linear(decoded, w, h, 0,
                              (unsigned char *)g_cache[slot].pixels,
                              COVER_TEX_SIZE, COVER_TEX_SIZE, 0,
                              STBIR_RGBA);
    stbi_image_free(decoded);

    sceKernelDcacheWritebackAll();

    g_cache[slot].width = COVER_TEX_SIZE;
    g_cache[slot].height = COVER_TEX_SIZE;
    g_cache[slot].last_used = ++g_tick;
    g_cache[slot].valid = true;
    snprintf(g_cache[slot].key, sizeof(g_cache[slot].key), "%s", key);

    return &g_cache[slot];
}

void image_draw_tex(const ImageTexture *tex, int x, int y, int w, int h) {
    if (!tex || !tex->valid || !tex->pixels) {
        return;
    }

    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, tex->width, tex->height, tex->width, tex->pixels);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    sceGuTexFlush();

    TexVertex *v = (TexVertex *)sceGuGetMemory(2 * sizeof(TexVertex));
    v[0].u = 0.0f;
    v[0].v = 0.0f;
    v[0].color = 0xFFFFFFFF;
    v[0].x = (float)x;
    v[0].y = (float)y;
    v[0].z = 0.0f;

    v[1].u = (float)tex->width;
    v[1].v = (float)tex->height;
    v[1].color = 0xFFFFFFFF;
    v[1].x = (float)(x + w);
    v[1].y = (float)(y + h);
    v[1].z = 0.0f;

    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
    sceGuDisable(GU_TEXTURE_2D);
}
