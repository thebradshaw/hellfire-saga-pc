#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "settings.h"
#include "hf_file.h"

Settings settings;

static char dir[1024];

const char *settings_dir(void)
{
  if (!dir[0])
  {
    char *p = SDL_GetPrefPath("HellFireSagaPC", "hellfire");
    snprintf(dir, sizeof(dir), "%s", p ? p : "./");
    SDL_free(p);
  }
  return dir;
}

static void defaults(void)
{
  memset(&settings, 0, sizeof(settings));
  settings.widescreen = SCREEN_MANIA;
#ifdef __ANDROID__
  settings.fullscreen = 1;
#else
  settings.fullscreen = 0;
#endif
  settings.vsync      = 1;
#ifdef __ANDROID__
  settings.scale_mode = SCALE_FIT;       /* phone screens: as big as it goes */
#else
  settings.scale_mode = SCALE_INTEGER;
#endif
  settings.volume     = 100;
  settings.fps120     = 0;
  settings.invincible = 0;
  settings.crt        = CRT_OFF;
  settings.native     = 1;
#ifdef HF_UWP
  settings.fullscreen = 1;
#endif
}

void settings_load(void)
{
  char path[1100], line[1200];
  FILE *f;

  defaults();
  snprintf(path, sizeof(path), "%ssettings.ini", settings_dir());
  f = hf_fopen(path, "r");
  if (!f) return;

  while (fgets(line, sizeof(line), f))
  {
    char *eq = strchr(line, '='), *val, *end;
    if (!eq) continue;
    *eq = 0;
    val = eq + 1;
    end = val + strlen(val);
    while (end > val && (end[-1] == '\n' || end[-1] == '\r')) *--end = 0;

    if      (!strcmp(line, "rom_path"))   snprintf(settings.rom_path, sizeof(settings.rom_path), "%s", val);
    else if (!strcmp(line, "widescreen")) { settings.widescreen = atoi(val); if (settings.widescreen < 0 || settings.widescreen >= SCREEN_COUNT) settings.widescreen = SCREEN_WIDE; }
    else if (!strcmp(line, "fullscreen")) settings.fullscreen = atoi(val) != 0;
    else if (!strcmp(line, "vsync"))      settings.vsync      = atoi(val) != 0;
    else if (!strcmp(line, "scale_mode")) settings.scale_mode = atoi(val) ? SCALE_FIT : SCALE_INTEGER;
    else if (!strcmp(line, "fps120"))     settings.fps120     = atoi(val) != 0;
    else if (!strcmp(line, "crt"))        settings.crt        = SDL_clamp(atoi(val), 0, CRT_COUNT - 1);
    else if (!strcmp(line, "invincible")) settings.invincible = atoi(val) != 0;
    else if (!strcmp(line, "native"))     settings.native     = atoi(val) != 0;
    else if (!strcmp(line, "volume"))     settings.volume     = SDL_clamp(atoi(val), 0, 100);
  }
  fclose(f);
#if defined(__ANDROID__) || defined(HF_UWP)
  settings.fullscreen = 1;   /* phones and consoles: always the whole screen */
#endif
}

void settings_save(void)
{
  char path[1100];
  FILE *f;

  snprintf(path, sizeof(path), "%ssettings.ini", settings_dir());
  f = hf_fopen(path, "w");
  if (!f) return;
  fprintf(f, "rom_path=%s\n",   settings.rom_path);
  fprintf(f, "widescreen=%d\n", settings.widescreen);
  fprintf(f, "fullscreen=%d\n", settings.fullscreen);
  fprintf(f, "vsync=%d\n",      settings.vsync);
  fprintf(f, "scale_mode=%d\n", settings.scale_mode);
  fprintf(f, "volume=%d\n",     settings.volume);
  fprintf(f, "fps120=%d\n",     settings.fps120);
  fprintf(f, "invincible=%d\n", settings.invincible);
  fprintf(f, "crt=%d\n",        settings.crt);
  fprintf(f, "native=%d\n",     settings.native);
  fclose(f);
}
