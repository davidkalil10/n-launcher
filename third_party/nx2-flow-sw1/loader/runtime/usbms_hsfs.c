// SPDX-License-Identifier: GPL-2.0-or-later
// The game loader on a Switch 1: a USB drive's game read through libusbhsfs (the menu's third_party/libusbhsfs, ISC), which mounts
// the drive's FAT32 or exFAT partition as ums0: for the C library's calls. The calls remote.c makes of the menu's own reader
// (menu/source/usb/usbms.h), which speaks to a Switch 2's usb:hs, are made here the same, for a Switch 1's. Only read.
//
// An image is one file, or a folder of parts 00, 01, ..., or Game.nsp.001, .002, ... beside where Game.nsp would be: read as one,
// as usbms.c reads it.
#if !defined(__SWITCH2__) && defined(NX2_LOADER)
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "usbhsfs.h"
#include "usbms.h"

#define MAX_PARTS 64

static UsbmsLog g_log;
static int g_started;
static char g_mount[40];  // ("ums0:": the drive read)
static char g_error[160];
static UsbmsInfo g_info;

static void said(const char *fmt, const char *a, unsigned long long b) {
    snprintf(g_error, sizeof g_error, fmt, a, b);
    if (g_log) g_log(g_error);
}

int usbms_open(UsbmsOpenService open_service, UsbmsLog log, u32 wait_ms) {
    (void)open_service;  // (libusbhsfs opens usb:hs itself)
    g_log = log;
    if (g_started) return 0;
    const Result rc = usbHsFsInitialize(0);
    if (R_FAILED(rc)) {
        said("libusbhsfs couldn't start%s (%llx)", "", (unsigned long long)rc);
        return -1;
    }
    g_started = 1;
    // (a drive in already: mounted on libusbhsfs's own thread, in a moment)
    UEvent *changed = usbHsFsGetStatusChangeUserEvent();
    for (u32 waited = 0; waited < wait_ms && !usbHsFsGetMountedDeviceCount(); waited += 100) {
        if (changed) waitSingle(waiterForUEvent(changed), 100000000ull);
        else svcSleepThread(100000000ull);
    }
    return 0;
}

int usbms_attach(u32 urb_size, u32 urbs) {
    g_info.urb_size = urb_size, g_info.urbs = urbs;  // (the Switch 2's reads; libusbhsfs makes its own)
    if (!g_started) return -1;
    if (!usbHsFsGetMountedDeviceCount()) {
        said(usbHsFsGetPhysicalDeviceCount() ? "the USB drive has no FAT32 or exFAT partition that could be read%s" : "no USB drive is in the console%s", "", 0);
        return usbHsFsGetPhysicalDeviceCount() ? -1 : USBMS_NO_DRIVE;
    }
    return 0;
}

int usbms_mount(void) {
    UsbHsFsDevice d;
    memset(&d, 0, sizeof d);
    if (usbHsFsListMountedDevices(&d, 1) != 1) {
        said("the USB drive went away%s", "", 0);
        return -1;
    }
    snprintf(g_mount, sizeof g_mount, "%s", d.name);
    g_info.vid = d.vid, g_info.pid = d.pid, g_info.fs_type = d.fs_type;
    g_info.block_size = 512, g_info.block_count = (u32)(d.capacity / 512 > 0xFFFFFFFFull ? 0xFFFFFFFFull : d.capacity / 512);
    snprintf(g_info.vendor, sizeof g_info.vendor, "%s", d.manufacturer);
    snprintf(g_info.product, sizeof g_info.product, "%s", d.product_name);
    return 0;
}

void usbms_close(void) {
    if (g_started) usbHsFsExit();
    g_started = 0, g_mount[0] = 0;
}

const UsbmsInfo *usbms_info(void) { return &g_info; }
const char *usbms_error(void) { return g_error; }

static int full_path(char *out, size_t n, const char *path) {
    return snprintf(out, n, "%s%s%s", g_mount, path[0] == '/' ? "" : "/", path) >= (int)n;
}

struct UsbmsImage {
    FILE *file[MAX_PARTS];
    u64 start[MAX_PARTS], size[MAX_PARTS], total, at;
    u32 count;
    int last;
};

UsbmsImage *usbms_image_open(const char *path, u64 *size) {
    char full[768];
    if (!g_mount[0] || full_path(full, sizeof full, path)) return NULL;
    struct stat st;
    const int cut = stat(full, &st) != 0;  // (Game.nsp.001 and on, or nothing)
    const int folder = cut || S_ISDIR(st.st_mode);
    UsbmsImage *image = calloc(1, sizeof *image);
    if (!image) return NULL;
    image->last = -1;
    for (u32 k = 0; k < (folder ? MAX_PARTS : 1); k++) {
        char part[800];
        if (cut) snprintf(part, sizeof part, "%s.%03u", full, k + 1);
        else if (folder) snprintf(part, sizeof part, "%s/%02u", full, k);
        else snprintf(part, sizeof part, "%s", full);
        struct stat ps;
        if (stat(part, &ps) || S_ISDIR(ps.st_mode) || ps.st_size <= 0) {
            if (folder && k) break;  // (the parts end at the first name that is not there)
            said(folder ? "%s: no part 00 (or .001) there" : "%s can't be read", path, 0);
            usbms_image_close(image);
            return NULL;
        }
        if (!(image->file[k] = fopen(part, "rb"))) {
            said("%s: a part can't be opened", path, 0);
            usbms_image_close(image);
            return NULL;
        }
        image->start[k] = image->total, image->size[k] = (u64)ps.st_size;
        image->total += (u64)ps.st_size, image->count = k + 1;
    }
    if (size) *size = image->total;
    return image;
}

int usbms_image_read(UsbmsImage *image, u64 offset, void *out, size_t size) {
    if (!image || offset > image->total || size > image->total - offset) return -1;
    u8 *to = out;
    while (size) {
        u32 k = 0;
        while (k + 1 < image->count && offset >= image->start[k + 1]) k++;
        const u64 in = offset - image->start[k];
        const size_t take = (size_t)(size < image->size[k] - in ? size : image->size[k] - in);
        if ((int)k != image->last || image->at != in) {
            if (fseeko(image->file[k], (off_t)in, SEEK_SET)) {
                image->last = -1;
                said("a seek in %s%llx failed", "", (unsigned long long)in);
                return -1;
            }
        }
        if (fread(to, 1, take, image->file[k]) != take) {
            image->last = -1;
            said("a read%s at %llx failed", "", (unsigned long long)in);
            return -1;
        }
        image->last = (int)k, image->at = in + take;
        to += take, offset += take, size -= take;
    }
    return 0;
}

void usbms_image_close(UsbmsImage *image) {
    if (!image) return;
    for (u32 k = 0; k < MAX_PARTS; k++)
        if (image->file[k]) fclose(image->file[k]);
    free(image);
}

u32 usbms_image_parts(const UsbmsImage *image) { return image ? image->count : 0; }

int usbms_list(const char *path, void (*each)(const char *name, int is_dir, u64 size, void *context), void *context) {
    char full[768];
    if (!g_mount[0] || full_path(full, sizeof full, path && *path ? path : "/")) return -1;
    DIR *d = opendir(full);
    if (!d) {
        said("%s isn't on the USB drive", path, 0);
        return -1;
    }
    int n = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char one[1100];
        struct stat st;
        snprintf(one, sizeof one, "%s%s%s", full, full[strlen(full) - 1] == '/' ? "" : "/", e->d_name);
        if (stat(one, &st)) continue;
        each(e->d_name, S_ISDIR(st.st_mode), S_ISDIR(st.st_mode) ? 0 : (u64)st.st_size, context);
        n++;
    }
    closedir(d);
    return n;
}
#endif
