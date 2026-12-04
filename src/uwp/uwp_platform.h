/*
 * uwp_platform.h - the few things the Xbox / UWP build does differently
 * (experimental). Built only with HF_UWP; the PC builds never see it.
 */
#ifndef HF_UWP_PLATFORM_H
#define HF_UWP_PLATFORM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the system file picker for the patched ROM. It doesn't wait: the
   chosen file is copied into the app's own storage in the background, and
   uwp_pick_rom_poll reports when that is done. */
void uwp_pick_rom_start(void);

/* 0 = nothing new, 1 = a ROM was copied (its path is in out),
   -1 = the copy failed. A cancelled picker reports nothing. */
int uwp_pick_rom_poll(char *out, size_t n);

/* Where a picked ROM is kept: rom.gen in the app's LocalState folder. A
   ROM uploaded there with the Xbox Device Portal is found too. */
void uwp_local_rom_path(char *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif
