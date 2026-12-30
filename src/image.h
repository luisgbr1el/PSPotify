#ifndef PSPOTIFY_IMAGE_H
#define PSPOTIFY_IMAGE_H

#include <stdbool.h>
#include <stddef.h>

#define COVER_TEX_SIZE 128

typedef struct {
    unsigned int *pixels; /* 128x128 RGBA8888 alinhado em 16 bytes */
    int width;
    int height;
    char key[64];
    unsigned int last_used;
    bool valid;
} ImageTexture;

void image_cache_init(void);
void image_cache_shutdown(void);
const ImageTexture *image_cache_get(const char *key);
const ImageTexture *image_cache_put_encoded(const char *key, const unsigned char *data, size_t len);
void image_draw_tex(const ImageTexture *tex, int x, int y, int w, int h);

#endif /* PSPOTIFY_IMAGE_H */
