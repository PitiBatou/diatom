/* RikuGame: values and file names the ARC-S launcher and Diatom's port must
 * agree on. Kept identical in diatom (port/arcs_shared.h) and TortOS
 * (src/device/arcs_shared.h); check-pads compares them. The evidence behind
 * the numbers is in each repo's DECISIONS.md. */
#ifndef ARCS_SHARED_H
#define ARCS_SHARED_H

/* Volume windows, as attenuation from raw 255 at levels 20 and 1, so both
 * sides round levels the same way. The speaker's and headphones' are the
 * Pixel 2's, provisional on the ARC-S. */
#define SPK_ATT_TOP     0
#define SPK_ATT_BOTTOM  87
#define HP_ATT_TOP      11
#define HP_ATT_BOTTOM   188
#define HDMI_ATT_TOP    0
#define HDMI_ATT_BOTTOM 107
#define USB_ATT_TOP     11
#define USB_ATT_BOTTOM  188

/* Software volumes plastron's ALSA config puts in front of HDMI and a DAC,
 * on the RK817's card */
#define HDMI_CTL        "HDMI Playback Volume"
#define USB_CTL         "USB Playback Volume"

/* Backlight rungs, equal ratios from the panel's lowest visible level */
static const unsigned char bright_ladder[] = {
	17, 22, 28, 36, 46, 58, 74, 95, 122, 156, 199, 255
};

/* Files in /tmp shared between the launcher and Diatom's port */
#define LEVELS_FILE          "/tmp/arcs-levels"
#define BEZEL_FILE           "/tmp/arcs-bezel"
#define BEZEL_HDMI_FILE      "/tmp/arcs-bezel-hdmi"
#define CORE_FILE            "/tmp/arcs-core"
#define PAUSE_SCREEN         "/tmp/arcs-pause-screen.bmp"
#define SETTINGS_OUTPUT_FILE "/tmp/arcs-settings-output"
#define OUTPUT_MOVED_FILE    "/tmp/arcs-output-moved"
#define HDMI_MOVED_FILE      "/tmp/arcs-hdmi-moved"

#endif
