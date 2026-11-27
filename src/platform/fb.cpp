#include "platform/fb.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace fr {

Framebuffer::Framebuffer() : fd_(-1), mem_(NULL) {
    memset(&info_, 0, sizeof(info_));
    surf_.px = NULL;
    surf_.w = surf_.h = 0;
    surf_.reset_dirty();
}

Framebuffer::~Framebuffer() { close(); }

bool Framebuffer::open(const char* device, char* err, size_t errlen) {
    close();

    fd_ = ::open(device, O_RDWR | O_CLOEXEC);
    if (fd_ < 0) {
        snprintf(err, errlen, "cannot open %s: %s (is the user in the 'video' group?)",
                 device, strerror(errno));
        return false;
    }

    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(fd_, FBIOGET_FSCREENINFO, &fix) < 0) {
        snprintf(err, errlen, "%s: cannot query framebuffer: %s", device, strerror(errno));
        close();
        return false;
    }

    memset(&info_, 0, sizeof(info_));
    memcpy(info_.id, fix.id, 16);
    info_.xres = var.xres;
    info_.yres = var.yres;
    info_.xres_virtual = var.xres_virtual;
    info_.yres_virtual = var.yres_virtual;
    info_.xoffset = var.xoffset;
    info_.yoffset = var.yoffset;
    info_.bpp = var.bits_per_pixel;
    info_.line_length = fix.line_length;
    info_.smem_len = fix.smem_len;
    info_.r_off = var.red.offset;    info_.r_len = var.red.length;
    info_.g_off = var.green.offset;  info_.g_len = var.green.length;
    info_.b_off = var.blue.offset;   info_.b_len = var.blue.length;
    info_.a_off = var.transp.offset; info_.a_len = var.transp.length;
    info_.fast_path = info_.bpp == 32 && info_.r_off == 16 && info_.r_len == 8 &&
                      info_.g_off == 8 && info_.g_len == 8 && info_.b_off == 0 && info_.b_len == 8;

    if (info_.bpp != 32 && info_.bpp != 24 && info_.bpp != 16) {
        snprintf(err, errlen, "%s: unsupported depth %d bpp", device, info_.bpp);
        close();
        return false;
    }
    if (fix.type != FB_TYPE_PACKED_PIXELS ||
        (fix.visual != FB_VISUAL_TRUECOLOR && fix.visual != FB_VISUAL_DIRECTCOLOR)) {
        snprintf(err, errlen, "%s: unsupported framebuffer type %u / visual %u", device,
                 (unsigned)fix.type, (unsigned)fix.visual);
        close();
        return false;
    }
    // The visible window must lie inside the mapped memory.
    size_t need = (size_t)(info_.yoffset + info_.yres - 1) * info_.line_length +
                  (size_t)(info_.xoffset + info_.xres) * (info_.bpp / 8);
    if (info_.xres <= 0 || info_.yres <= 0 || need > info_.smem_len) {
        snprintf(err, errlen, "%s: inconsistent geometry (%dx%d, stride %d, mem %u)", device,
                 info_.xres, info_.yres, info_.line_length, info_.smem_len);
        close();
        return false;
    }

    void* m = mmap(NULL, info_.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (m == MAP_FAILED) {
        snprintf(err, errlen, "%s: mmap failed: %s", device, strerror(errno));
        close();
        return false;
    }
    mem_ = (uint8_t*)m;

    surf_.w = info_.xres;
    surf_.h = info_.yres;
    surf_.px = (uint32_t*)calloc((size_t)surf_.w * surf_.h, sizeof(uint32_t));
    if (!surf_.px) {
        snprintf(err, errlen, "out of memory for %dx%d backbuffer", surf_.w, surf_.h);
        close();
        return false;
    }
    surf_.reset_dirty();
    return true;
}

void Framebuffer::close() {
    if (mem_) {
        munmap(mem_, info_.smem_len);
        mem_ = NULL;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    free(surf_.px);
    surf_.px = NULL;
    surf_.w = surf_.h = 0;
}

static inline uint32_t pack_channel(uint32_t v8, int off, int len) {
    return len >= 8 ? (v8 << (len - 8)) << off : (v8 >> (8 - len)) << off;
}

void Framebuffer::copy_rect(int x, int y, int w, int h) {
    const int bytespp = info_.bpp / 8;
    for (int row = y; row < y + h; ++row) {
        const uint32_t* src = surf_.px + (size_t)row * surf_.w + x;
        uint8_t* dst = mem_ + (size_t)(row + info_.yoffset) * info_.line_length +
                       (size_t)(x + info_.xoffset) * bytespp;
        if (info_.fast_path) {
            memcpy(dst, src, (size_t)w * 4);
            continue;
        }
        for (int i = 0; i < w; ++i) {
            uint32_t c = src[i];
            uint32_t r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
            uint32_t v = pack_channel(r, info_.r_off, info_.r_len) |
                         pack_channel(g, info_.g_off, info_.g_len) |
                         pack_channel(b, info_.b_off, info_.b_len);
            if (info_.a_len) v |= ((1u << info_.a_len) - 1) << info_.a_off;
            if (bytespp == 4) {
                memcpy(dst + (size_t)i * 4, &v, 4);
            } else if (bytespp == 2) {
                uint16_t v16 = (uint16_t)v;
                memcpy(dst + (size_t)i * 2, &v16, 2);
            } else {
                dst[i * 3 + 0] = v & 0xff;
                dst[i * 3 + 1] = (v >> 8) & 0xff;
                dst[i * 3 + 2] = (v >> 16) & 0xff;
            }
        }
    }
}

void Framebuffer::present() {
    if (!mem_ || !surf_.has_dirty()) return;
    copy_rect(surf_.dx0, surf_.dy0, surf_.dx1 - surf_.dx0, surf_.dy1 - surf_.dy0);
    surf_.reset_dirty();
}

void Framebuffer::clear_device() {
    if (!mem_) return;
    const int bytespp = info_.bpp / 8;
    for (int row = 0; row < info_.yres; ++row) {
        memset(mem_ + (size_t)(row + info_.yoffset) * info_.line_length +
                   (size_t)info_.xoffset * bytespp,
               0, (size_t)info_.xres * bytespp);
    }
}

}  // namespace fr
