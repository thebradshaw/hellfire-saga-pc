/*
 * android.h - the few things the Android app does differently.
 *
 * Phones have no drag and drop, so the launcher asks Android's file picker
 * for the ROM. The Java side (android/app/src/main/java/.../HellfireActivity)
 * copies the chosen file into the app's own folder and hands its path back
 * as an SDL drop event, the same way a file dropped on the PC window arrives.
 */
#ifndef HF_ANDROID_H
#define HF_ANDROID_H

#include <stddef.h>

/* Opens the system file picker. */
void android_pick_rom(void);

/* A picked ROM passed the check: moves the copy to its lasting place and
   writes that path to out. Returns 0 (and leaves out alone) if it can't. */
int android_keep_rom(const char *picked, char *out, size_t n);

/* A picked file was not the right ROM: deletes the copy. */
void android_drop_rom(const char *picked);

#endif
