#include "platform/battery.h"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace fr {

namespace {

const char* const kBus = "/dev/i2c-0";
const int kAxp209 = 0x34;

// One register read as a single combined transaction (write the register
// number, repeated start, read one byte).  Nothing is ever written to a
// register: the kernel's own AXP driver shares this chip.
bool read_reg(int fd, int reg, int* value) {
    unsigned char r = (unsigned char)reg, v = 0;
    struct i2c_msg msgs[2];
    memset(msgs, 0, sizeof(msgs));
    msgs[0].addr = kAxp209;
    msgs[0].flags = 0;
    msgs[0].len = 1;
    msgs[0].buf = &r;
    msgs[1].addr = kAxp209;
    msgs[1].flags = I2C_M_RD;
    msgs[1].len = 1;
    msgs[1].buf = &v;
    struct i2c_rdwr_ioctl_data data;
    data.msgs = msgs;
    data.nmsgs = 2;
    if (ioctl(fd, I2C_RDWR, &data) != 2) return false;
    *value = v;
    return true;
}

bool read_from_chip(BatteryStatus* out) {
    int fd = open(kBus, O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    int status = 0, mode = 0, gauge = 0, vhi = 0, vlo = 0;
    // 0x00 power status, 0x01 charge status, 0xB9 fuel gauge
    bool ok = read_reg(fd, 0x00, &status) && read_reg(fd, 0x01, &mode) && read_reg(fd, 0xB9, &gauge);
    bool have_v = ok && read_reg(fd, 0x78, &vhi) && read_reg(fd, 0x79, &vlo);
    close(fd);
    if (!ok) return false;
    if (!(mode & 0x20)) return false;            // no battery connected
    out->percent = gauge & 0x7f;                 // bit 7 only flags "gauge suspended"
    if (out->percent > 100) out->percent = 100;
    out->charging = (mode & 0x40) != 0;
    out->external_power = (status & 0xA0) != 0;  // ACIN or VBUS present
    out->volts = have_v ? (float)((vhi << 4) | (vlo & 0x0f)) * 0.0011f : 0.0f;
    out->source = "AXP209 over /dev/i2c-0";
    out->valid = true;
    return true;
}

bool read_int_file(const char* path, int* value) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    const bool ok = fscanf(f, "%d", value) == 1;
    fclose(f);
    return ok;
}

bool read_from_files(BatteryStatus* out) {
    int pct = 0, chg = 0;
    if (!read_int_file("/usr/local/lib/chip-battery-status/percentage", &pct)) return false;
    read_int_file("/usr/local/lib/chip-battery-status/charging", &chg);
    out->percent = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
    out->charging = chg != 0;
    out->external_power = chg != 0;
    out->volts = 0.0f;
    out->source = "chip-battery-status files";
    out->valid = true;
    return true;
}

}  // namespace

bool read_battery(BatteryStatus* out) {
    memset(out, 0, sizeof(*out));
    out->source = "unavailable";
    return read_from_chip(out) || read_from_files(out);
}

}  // namespace fr
