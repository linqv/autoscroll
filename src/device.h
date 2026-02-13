#ifndef DEVICE_H
#define DEVICE_H

#include <linux/uinput.h>
#include <stdbool.h>

struct device {
    int  evdev_fd;
    int  uinput_fd;
    bool grab_active;
    char name[256];
    char path[256];
};

int  device_open(struct device *dev, const char *name, const char *path);
int  device_grab(struct device *dev);
void device_ungrab(struct device *dev);
void device_close(struct device *dev);

#endif
