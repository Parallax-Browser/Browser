#ifndef PARALLAX_WII_STORAGE_H
#define PARALLAX_WII_STORAGE_H
#include <fat.h>
#include <ogc/usbstorage.h>
#include <stdio.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *wii_storage(void) {
    static const char *const dirs[] = { "sd:/parallax", "usb:/parallax" };
    fatInitDefault();
    if (!GetDeviceOpTab("sd:") && !GetDeviceOpTab("usb:"))
        for (int i = 0; i < 20 && !fatMountSimple("usb", &__io_usbstorage); i++) usleep(100000);
    struct stat st;
    for (int i = 0; i < 2; i++) if (GetDeviceOpTab(dirs[i]) && !stat(dirs[i], &st)) return dirs[i];
    for (int i = 0; i < 2; i++) if (GetDeviceOpTab(dirs[i])) return dirs[i];
    return 0;
}
static const char *wii_path(const char *dir, const char *name) {
    static char path[96]; snprintf(path, sizeof path, "%s/%s", dir, name); return path;
}
#endif
