// Linux framebuffer output with a software backbuffer.
//
// All drawing happens in a 32-bit XRGB8888 backbuffer (see gfx/draw.h).  Only
// the dirty rectangle is copied to the device on present(), converting to the
// device pixel format if it is not already XRGB8888.
#ifndef FRAGMENTS_PLATFORM_FB_H
#define FRAGMENTS_PLATFORM_FB_H

#include <stddef.h>
#include <stdint.h>

#include "gfx/draw.h"

namespace fr {

struct FbInfo {
    char id[17];
    int xres, yres;
    int xres_virtual, yres_virtual;
    int xoffset, yoffset;
    int bpp;
    int line_length;      // bytes per scanline
    unsigned smem_len;    // mapped framebuffer memory in bytes
    int r_off, r_len, g_off, g_len, b_off, b_len, a_off, a_len;
    bool fast_path;       // device format is XRGB8888 (straight row copies)
};

class Framebuffer {
public:
    Framebuffer();
    ~Framebuffer();

    // Returns false and fills err on failure.
    bool open(const char* device, char* err, size_t errlen);
    void close();
    bool is_open() const { return fd_ >= 0; }

    const FbInfo& info() const { return info_; }
    Surface& surface() { return surf_; }

    // Copy the surface's dirty rectangle to the device and reset it.
    void present();
    // Zero the visible area of the device (used on exit).
    void clear_device();

private:
    Framebuffer(const Framebuffer&);
    Framebuffer& operator=(const Framebuffer&);

    void copy_rect(int x, int y, int w, int h);

    int fd_;
    uint8_t* mem_;
    FbInfo info_;
    Surface surf_;
};

}  // namespace fr

#endif
