#ifndef PSPOTIFY_STORAGE_H
#define PSPOTIFY_STORAGE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSPOTIFY_BASE_DIR  "ms0:/PSP/GAME/PSPotify"
#define PSPOTIFY_CACHE_DIR "ms0:/PSP/GAME/PSPotify/cache"

int storage_init(void);
int storage_write_file(const char *path, const void *data, size_t size);
void *storage_read_file(const char *path, size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* PSPOTIFY_STORAGE_H */
