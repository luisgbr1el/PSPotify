#include "storage.h"

#include <pspiofilemgr.h>
#include <stdlib.h>

int storage_init(void) {
    sceIoMkdir("ms0:/PSP", 0777);
    sceIoMkdir("ms0:/PSP/GAME", 0777);
    sceIoMkdir(PSPOTIFY_BASE_DIR, 0777);
    sceIoMkdir(PSPOTIFY_CACHE_DIR, 0777);
    return 0;
}

int storage_write_file(const char *path, const void *data, size_t size) {
    SceUID fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        return -1;
    }
    int written = sceIoWrite(fd, data, (SceSize)size);
    sceIoClose(fd);
    return (written == (int)size) ? 0 : -1;
}

void *storage_read_file(const char *path, size_t *out_size) {
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0777);
    if (fd < 0) {
        return NULL;
    }
    SceOff size = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoLseek(fd, 0, PSP_SEEK_SET);
    if (size <= 0 || size > 4 * 1024 * 1024) {
        sceIoClose(fd);
        return NULL;
    }
    void *buf = malloc((size_t)size + 1);
    if (!buf) {
        sceIoClose(fd);
        return NULL;
    }
    int read = sceIoRead(fd, buf, (SceSize)size);
    sceIoClose(fd);
    if (read != (int)size) {
        free(buf);
        return NULL;
    }
    ((char *)buf)[size] = '\0';
    if (out_size) {
        *out_size = (size_t)size;
    }
    return buf;
}
