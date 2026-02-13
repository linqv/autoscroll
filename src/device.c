#include "device.h"
#include "log.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BITS_PER_LONG (sizeof(unsigned long) * 8)
#define NBITS(x)     (((x) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define BIT_WORD(b)  ((b) / BITS_PER_LONG)
#define BIT_MASK(b)  (1UL << ((b) % BITS_PER_LONG))
#define TEST_BIT(a, b) ((a)[BIT_WORD(b)] & BIT_MASK(b))

static bool is_mouse(int fd)
{
    unsigned long rel_bits[NBITS(REL_MAX)] = {0};
    unsigned long key_bits[NBITS(KEY_MAX)] = {0};

    if (ioctl(fd, EVIOCGBIT(EV_REL, sizeof(rel_bits)), rel_bits) < 0)
        return false;
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0)
        return false;

    return TEST_BIT(rel_bits, REL_X) &&
           TEST_BIT(rel_bits, REL_Y) &&
           TEST_BIT(key_bits, BTN_LEFT) &&
           TEST_BIT(key_bits, BTN_MIDDLE);
}

static int find_mouse(const char *want_name, const char *want_path)
{
    if (want_path[0] != '\0') {
        int fd = open(want_path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) {
            LOG_ERR("cannot open device %s: %s", want_path, strerror(errno));
            return -1;
        }
        if (!is_mouse(fd)) {
            LOG_ERR("%s is not a supported mouse device (needs BTN_MIDDLE)", want_path);
            close(fd);
            return -1;
        }
        char name[256] = "unknown";
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        LOG_INFO("selected_device=%s device_path=%s", name, want_path);
        return fd;
    }

    DIR *dir = opendir("/dev/input");
    if (!dir) {
        LOG_ERR("cannot open /dev/input: %s", strerror(errno));
        return -1;
    }

    struct dirent *ent;
    int found_fd = -1;

    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "event", 5) != 0)
            continue;

        char path[280];
        snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);

        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;

        if (!is_mouse(fd)) {
            close(fd);
            continue;
        }

        char name[256] = "unknown";
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);

        if (want_name[0] != '\0') {
            if (strstr(name, want_name) == NULL) {
                close(fd);
                continue;
            }
        }

        LOG_INFO("selected_device=%s device_path=%s", name, path);
        found_fd = fd;
        break;
    }

    closedir(dir);
    if (found_fd < 0)
        LOG_ERR("no suitable mouse device found");
    return found_fd;
}

static int create_uinput(int evdev_fd)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        LOG_ERR("cannot open /dev/uinput: %s", strerror(errno));
        return -1;
    }

    /* clone event types from source device */
    unsigned long ev_bits[NBITS(EV_MAX)] = {0};
    ioctl(evdev_fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits);

    for (int ev = 0; ev < EV_MAX; ev++) {
        if (!TEST_BIT(ev_bits, ev))
            continue;
        ioctl(fd, UI_SET_EVBIT, ev);

        unsigned long code_bits[NBITS(KEY_MAX)] = {0};
        int max_code = 0;

        switch (ev) {
        case EV_KEY: max_code = KEY_MAX; break;
        case EV_REL: max_code = REL_MAX; break;
        case EV_ABS: max_code = ABS_MAX; break;
        case EV_MSC: max_code = MSC_MAX; break;
        default: continue;
        }

        ioctl(evdev_fd, EVIOCGBIT(ev, sizeof(code_bits)), code_bits);
        for (int c = 0; c < max_code; c++) {
            if (!TEST_BIT(code_bits, c))
                continue;
            switch (ev) {
            case EV_KEY: ioctl(fd, UI_SET_KEYBIT, c); break;
            case EV_REL: ioctl(fd, UI_SET_RELBIT, c); break;
            case EV_ABS: ioctl(fd, UI_SET_ABSBIT, c); break;
            case EV_MSC: ioctl(fd, UI_SET_MSCBIT, c); break;
            }
        }
    }

    /* ensure hi-res scroll axes are registered */
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL_HI_RES);
    ioctl(fd, UI_SET_RELBIT, REL_HWHEEL_HI_RES);

    struct uinput_setup setup = {0};
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "autoscroll-virtual-mouse");
    setup.id.bustype = BUS_VIRTUAL;
    setup.id.vendor  = 0x1234;
    setup.id.product = 0x5678;
    setup.id.version = 1;

    if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 ||
        ioctl(fd, UI_DEV_CREATE) < 0) {
        LOG_ERR("uinput device creation failed: %s", strerror(errno));
        close(fd);
        return -1;
    }

    LOG_INFO("uinput virtual device created");
    return fd;
}

int device_open(struct device *dev, const char *name, const char *path)
{
    memset(dev, 0, sizeof(*dev));
    dev->evdev_fd = -1;
    dev->uinput_fd = -1;

    dev->evdev_fd = find_mouse(name ? name : "", path ? path : "");
    if (dev->evdev_fd < 0)
        return -1;

    ioctl(dev->evdev_fd, EVIOCGNAME(sizeof(dev->name)), dev->name);
    if (path && path[0])
        snprintf(dev->path, sizeof(dev->path), "%s", path);

    dev->uinput_fd = create_uinput(dev->evdev_fd);
    if (dev->uinput_fd < 0) {
        close(dev->evdev_fd);
        dev->evdev_fd = -1;
        return -1;
    }

    return 0;
}

int device_grab(struct device *dev)
{
    if (ioctl(dev->evdev_fd, EVIOCGRAB, 1) < 0) {
        LOG_ERR("EVIOCGRAB failed: %s", strerror(errno));
        return -1;
    }
    dev->grab_active = true;
    LOG_INFO("grab_acquired=true");
    return 0;
}

void device_ungrab(struct device *dev)
{
    if (dev->grab_active && dev->evdev_fd >= 0) {
        ioctl(dev->evdev_fd, EVIOCGRAB, 0);
        dev->grab_active = false;
        LOG_INFO("grab_released=true");
    }
}

void device_close(struct device *dev)
{
    device_ungrab(dev);
    if (dev->uinput_fd >= 0) {
        ioctl(dev->uinput_fd, UI_DEV_DESTROY);
        close(dev->uinput_fd);
        dev->uinput_fd = -1;
    }
    if (dev->evdev_fd >= 0) {
        close(dev->evdev_fd);
        dev->evdev_fd = -1;
    }
}
