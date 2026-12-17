/* Display stage: window size presets, scaled presentation and the Options row. */
#ifndef PVZ_DISPLAY_H
#define PVZ_DISPLAY_H

#include <windows.h>

/* Shared log helpers from widescreen.c. */
void log_add(const char *s);
void log_uint(unsigned v);
void log_flush(void);

/*
 * Reads pvz_widescreen.ini (next to the DLL) and installs the display hooks. Must run
 * after the widescreen layout patches, because several sites hold their patched bytes.
 * Returns NULL on success or the reason nothing was changed.
 */
const char *display_init(HMODULE self);

/* Describes the active settings for the log, e.g. "window 1920x1080, menus full width". */
void display_log_settings(void);

#endif
