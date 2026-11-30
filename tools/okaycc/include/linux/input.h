/* <linux/input.h> for okay-cc: the parts of the Linux input event interface (evdev, /dev/input/event*)
 * that programs read and write, written from the kernel's documentation (Documentation/input/input.rst,
 * event-codes.rst, gamepad.rst, ff.rst) and the ioctl number layout of ioctl(2) (the request number
 * holds the transfer direction in bits 30-31, the argument size in bits 16-29, the type letter in bits
 * 8-15 and the command number in bits 0-7; read is 2, write 1). Our own header and layout; the values
 * are the ones the kernel uses, which a program compiled with okay-cc must send. The structures are
 * laid out as the x86-64 kernel reads and writes them. Not done: the full key list (only the gamepad
 * and joystick buttons and the button ranges are named), multitouch and the other force-feedback
 * effects' members beyond their sizes. */
#pragma once
#include <sys/ioctl.h>
#include <sys/select.h> /* struct timeval */

/* One event as read() returns it: when, the event type, its code and its value. */
struct input_event {
    struct timeval time;
    unsigned short type;
    unsigned short code;
    int value;
};
/* The device's identity (EVIOCGID). */
struct input_id {
    unsigned short bustype;
    unsigned short vendor;
    unsigned short product;
    unsigned short version;
};
/* An absolute axis: its value now, range, noise filter, dead zone and units (EVIOCGABS). */
struct input_absinfo {
    int value;
    int minimum;
    int maximum;
    int fuzz;
    int flat;
    int resolution;
};

/* Event types. */
#define EV_SYN 0x00
#define EV_KEY 0x01
#define EV_REL 0x02
#define EV_ABS 0x03
#define EV_MSC 0x04
#define EV_SW 0x05
#define EV_LED 0x11
#define EV_SND 0x12
#define EV_REP 0x14
#define EV_FF 0x15
#define EV_PWR 0x16
#define EV_FF_STATUS 0x17
#define EV_MAX 0x1f
#define EV_CNT (EV_MAX + 1)
/* Synchronization events. */
#define SYN_REPORT 0
#define SYN_CONFIG 1
#define SYN_MT_REPORT 2
#define SYN_DROPPED 3

/* Buttons: the ranges, then the joystick and gamepad ones (gamepad.rst). */
#define BTN_MISC 0x100
#define BTN_0 0x100
#define BTN_MOUSE 0x110
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111
#define BTN_MIDDLE 0x112
#define BTN_JOYSTICK 0x120
#define BTN_TRIGGER 0x120
#define BTN_THUMB 0x121
#define BTN_THUMB2 0x122
#define BTN_TOP 0x123
#define BTN_TOP2 0x124
#define BTN_PINKIE 0x125
#define BTN_BASE 0x126
#define BTN_GAMEPAD 0x130
#define BTN_SOUTH 0x130
#define BTN_A BTN_SOUTH
#define BTN_EAST 0x131
#define BTN_B BTN_EAST
#define BTN_C 0x132
#define BTN_NORTH 0x133
#define BTN_X BTN_NORTH
#define BTN_WEST 0x134
#define BTN_Y BTN_WEST
#define BTN_Z 0x135
#define BTN_TL 0x136
#define BTN_TR 0x137
#define BTN_TL2 0x138
#define BTN_TR2 0x139
#define BTN_SELECT 0x13a
#define BTN_START 0x13b
#define BTN_MODE 0x13c
#define BTN_THUMBL 0x13d
#define BTN_THUMBR 0x13e
#define BTN_DIGI 0x140
#define BTN_TOUCH 0x14a
#define BTN_DPAD_UP 0x220
#define BTN_DPAD_DOWN 0x221
#define BTN_DPAD_LEFT 0x222
#define BTN_DPAD_RIGHT 0x223
#define KEY_RESERVED 0
#define KEY_ESC 1
#define KEY_MAX 0x2ff
#define KEY_CNT (KEY_MAX + 1)

/* Relative axes. */
#define REL_X 0x00
#define REL_Y 0x01
#define REL_Z 0x02
#define REL_HWHEEL 0x06
#define REL_WHEEL 0x08
#define REL_MAX 0x0f
#define REL_CNT (REL_MAX + 1)

/* Absolute axes. */
#define ABS_X 0x00
#define ABS_Y 0x01
#define ABS_Z 0x02
#define ABS_RX 0x03
#define ABS_RY 0x04
#define ABS_RZ 0x05
#define ABS_THROTTLE 0x06
#define ABS_RUDDER 0x07
#define ABS_WHEEL 0x08
#define ABS_GAS 0x09
#define ABS_BRAKE 0x0a
#define ABS_HAT0X 0x10
#define ABS_HAT0Y 0x11
#define ABS_HAT1X 0x12
#define ABS_HAT1Y 0x13
#define ABS_HAT2X 0x14
#define ABS_HAT2Y 0x15
#define ABS_HAT3X 0x16
#define ABS_HAT3Y 0x17
#define ABS_PRESSURE 0x18
#define ABS_DISTANCE 0x19
#define ABS_TILT_X 0x1a
#define ABS_TILT_Y 0x1b
#define ABS_TOOL_WIDTH 0x1c
#define ABS_VOLUME 0x20
#define ABS_MISC 0x28
#define ABS_MAX 0x3f
#define ABS_CNT (ABS_MAX + 1)

/* Bus types (input_id.bustype). */
#define BUS_PCI 0x01
#define BUS_USB 0x03
#define BUS_HIL 0x04
#define BUS_BLUETOOTH 0x05
#define BUS_VIRTUAL 0x06
#define BUS_I8042 0x11
#define BUS_HOST 0x19

/* Force feedback (ff.rst): the effect types, then the effect a program uploads with EVIOCSFF. */
#define FF_RUMBLE 0x50
#define FF_PERIODIC 0x51
#define FF_CONSTANT 0x52
#define FF_SPRING 0x53
#define FF_FRICTION 0x54
#define FF_DAMPER 0x55
#define FF_INERTIA 0x56
#define FF_RAMP 0x57
#define FF_SQUARE 0x58
#define FF_TRIANGLE 0x59
#define FF_SINE 0x5a
#define FF_SAW_UP 0x5b
#define FF_SAW_DOWN 0x5c
#define FF_CUSTOM 0x5d
#define FF_GAIN 0x60
#define FF_AUTOCENTER 0x61
#define FF_MAX 0x7f
#define FF_CNT (FF_MAX + 1)
struct ff_replay {
    unsigned short length; /* milliseconds */
    unsigned short delay;
};
struct ff_trigger {
    unsigned short button;
    unsigned short interval;
};
struct ff_envelope {
    unsigned short attack_length;
    unsigned short attack_level;
    unsigned short fade_length;
    unsigned short fade_level;
};
struct ff_constant_effect {
    short level;
    struct ff_envelope envelope;
};
struct ff_ramp_effect {
    short start_level;
    short end_level;
    struct ff_envelope envelope;
};
struct ff_condition_effect {
    unsigned short right_saturation;
    unsigned short left_saturation;
    short right_coeff;
    short left_coeff;
    unsigned short deadband;
    short center;
};
struct ff_periodic_effect {
    unsigned short waveform;
    unsigned short period;
    short magnitude;
    short offset;
    unsigned short phase;
    struct ff_envelope envelope;
    unsigned int custom_len;
    short *custom_data;
};
struct ff_rumble_effect {
    unsigned short strong_magnitude;
    unsigned short weak_magnitude;
};
struct ff_effect {
    unsigned short type;
    short id; /* -1: the kernel gives the effect a number */
    unsigned short direction;
    struct ff_trigger trigger;
    struct ff_replay replay;
    union {
        struct ff_constant_effect constant;
        struct ff_ramp_effect ramp;
        struct ff_periodic_effect periodic;
        struct ff_condition_effect condition[2];
        struct ff_rumble_effect rumble;
    } u;
};

/* The evdev requests (type letter 'E'). __OKAY_EVIOC(direction, number, size). */
#define __OKAY_EVIOC(dir, nr, size) \
    ((unsigned long)(((unsigned long)(dir) << 30) | ((unsigned long)(size) << 16) | ((unsigned long)'E' << 8) | (unsigned long)(nr)))
#define EVIOCGVERSION __OKAY_EVIOC(2, 0x01, sizeof(int))
#define EVIOCGID __OKAY_EVIOC(2, 0x02, sizeof(struct input_id))
#define EVIOCGREP __OKAY_EVIOC(2, 0x03, 2 * sizeof(unsigned int))
#define EVIOCSREP __OKAY_EVIOC(1, 0x03, 2 * sizeof(unsigned int))
#define EVIOCGNAME(len) __OKAY_EVIOC(2, 0x06, len)
#define EVIOCGPHYS(len) __OKAY_EVIOC(2, 0x07, len)
#define EVIOCGUNIQ(len) __OKAY_EVIOC(2, 0x08, len)
#define EVIOCGPROP(len) __OKAY_EVIOC(2, 0x09, len)
#define EVIOCGKEY(len) __OKAY_EVIOC(2, 0x18, len)
#define EVIOCGLED(len) __OKAY_EVIOC(2, 0x19, len)
#define EVIOCGSND(len) __OKAY_EVIOC(2, 0x1a, len)
#define EVIOCGSW(len) __OKAY_EVIOC(2, 0x1b, len)
#define EVIOCGBIT(ev, len) __OKAY_EVIOC(2, 0x20 + (ev), len)
#define EVIOCGABS(abs) __OKAY_EVIOC(2, 0x40 + (abs), sizeof(struct input_absinfo))
#define EVIOCSABS(abs) __OKAY_EVIOC(1, 0xc0 + (abs), sizeof(struct input_absinfo))
#define EVIOCSFF __OKAY_EVIOC(1, 0x80, sizeof(struct ff_effect))
#define EVIOCRMFF __OKAY_EVIOC(1, 0x81, sizeof(int))
#define EVIOCGEFFECTS __OKAY_EVIOC(2, 0x84, sizeof(int))
#define EVIOCGRAB __OKAY_EVIOC(1, 0x90, sizeof(int))
