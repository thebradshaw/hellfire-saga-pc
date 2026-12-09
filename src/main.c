/*
 * main.c - HellFire Saga PC: window, main loop, launcher <-> game switching.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "emu.h"
#include "audio.h"
#include "video.h"
#include "controls.h"
#include "gfx.h"
#include "settings.h"
#include "launcher.h"
#include "widescreen.h"
#include "gamefx.h"
#include "soundtrack.h"
#include "interp.h"
#include "native.h"
#include "hf_file.h"
#ifdef HF_UWP
#include "uwp/uwp_platform.h"
#endif
#include "touch.h"
#include "recomp/tcc_build.h"

#define WIDE_EXTRA_COLUMNS  10   /* 320 + 10*8 = 400 pixels */
#define MANIA_EXTRA_COLUMNS 13   /* 320 + 13*8 = 424 pixels, and 240 lines: Sonic Mania's picture */

typedef enum { MODE_LAUNCHER, MODE_GAME, MODE_PAUSED } Mode;

static uint32_t launcher_px[LAUNCHER_W * LAUNCHER_H];
static uint32_t pause_px[576 * 240];
static uint32_t game_px[576 * 240];    /* game frame + bars, as shown */
static int      game_w, game_h;
static int16_t  sound[4096 * 2];

/* ---- native code ------------------------------------------------------------
   Code addresses the interpreter had to run last time (the recompiler missed
   them) are kept in native_entries.txt and recompiled next launch. */

#define MAX_ENTRIES 65536
static uint32_t entries[MAX_ENTRIES];
static size_t   n_entries;

static void entries_path(char *out, size_t n)
{
  snprintf(out, n, "%snative_entries.txt", settings_dir());
}

static void load_entries(void)
{
  char path[1200], line[64];
  FILE *f;
  n_entries = 0;
  entries_path(path, sizeof(path));
  f = hf_fopen(path, "r");
  if (!f) return;
  while (n_entries < MAX_ENTRIES && fgets(line, sizeof(line), f))
  {
    unsigned long a = strtoul(line, NULL, 16);
    if (a && a < 0x400000 && !(a & 1)) entries[n_entries++] = (uint32_t)a;
  }
  fclose(f);
}

static void save_missed(void)
{
  static uint32_t missed[MAX_ENTRIES];
  char path[1200];
  size_t n, i;
  FILE *f;
  if (!native_active()) return;
  n = native_missed(missed, MAX_ENTRIES);
  if (n > MAX_ENTRIES) n = MAX_ENTRIES;
  if (!n) return;
  entries_path(path, sizeof(path));
  f = hf_fopen(path, "a");
  if (!f) return;
  for (i = 0; i < n; i++) fprintf(f, "%06X\n", missed[i]);
  fclose(f);
}

static void stop_game(void)
{
  save_missed();
  interp_stop();
  emu_unload();
}

static void start_native(void)
{
  NativeInfo info;
  launcher_native_status[0] = 0;
  if (!settings.native) return;
  load_entries();
  if (native_start(entries, n_entries, &info))
    snprintf(launcher_native_status, sizeof(launcher_native_status),
             "Native: %u instructions of C", info.native);
  else
    snprintf(launcher_native_status, sizeof(launcher_native_status),
             "Emulated (native build failed)");
  SDL_Log("native code: %s %s (%.2fs to write, %.2fs to build)", launcher_native_status, info.error,
          info.gen_seconds, info.build_seconds);
}

static int start_game(void)
{
  char sram_path[1200];
  int mania = settings.widescreen == SCREEN_MANIA;
  int columns = mania ? MANIA_EXTRA_COLUMNS : settings.widescreen ? WIDE_EXTRA_COLUMNS : 0;
  snprintf(sram_path, sizeof(sram_path), "%shellfire.srm", settings_dir());
  if (!emu_load(settings.rom_path, sram_path, columns))
  {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "HellFire Saga",
                             "The ROM could not be loaded.", video_window());
    return 0;
  }
  /* Make the game draw its level and sprites across the extra columns. */
  if (columns) widescreen_apply(columns, mania);
  gamefx_fix_rom();
  gamefx_set_tall(mania);
  video_fit_game(320 + columns * 8, mania ? 240 : 224);
  gamefx_reset();
  gamefx_set_invincible(settings.invincible);
  /* 120 FPS: in-between frames (its sprite hooks are ROM patches too). */
  if (!settings.fps120 || !interp_start()) interp_stop();
  /* After every ROM patch: recompile the code exactly as it will run. */
  start_native();
  game_w = game_h = 0;
  audio_clear();
  return 1;
}

/* Copies the shown game frame so the pause menu can draw over it. */
static Canvas snapshot_frame(void)
{
  Canvas c;
  memcpy(pause_px, game_px, sizeof(pause_px));
  c.px = pause_px; c.w = game_w; c.h = game_h; c.pitch = game_w;
  return c;
}

static void run_one_frame(void)
{
  int n;
  emu_set_pad(controls_pad() | touch_pad());
  n = emu_run_frame(sound);
  audio_push(sound, n, settings.volume);
  gamefx_frame();
}

/* Copies the game frame, adds the bars and fixes, and shows it. dt is the
   real time since the last present, for smooth bar motion. in_between:
   show the 120 FPS mode's in-between frame for the latest game frame. */
static void present_game(double dt, int in_between)
{
  int w, h, pitch, y;
  const uint32_t *px = in_between ? interp_frame(&w, &h, &pitch) : NULL;
  if (!px) px = emu_frame(&w, &h, &pitch);
  if (w > 576) w = 576;
  if (h > 240) h = 240;
  for (y = 0; y < h; y++)
    memcpy(game_px + y * w, (const uint8_t *)px + (size_t)y * pitch, (size_t)w * 4);
  game_w = w; game_h = h;
  gamefx_draw(game_px, w, h, w, dt);
  video_present_crt(game_px, w, h, w * 4, settings.scale_mode, settings.crt);
}

/* The refresh time (seconds), from the last 120 frame times: the median
   rejects missed and doubled refreshes, then the mean of the samples near
   it smooths out timing noise. 0 until there are enough samples. */
static double measure_refresh(double dt)
{
  enum { N = 120 };
  static double hist[N], estimate;
  static int count, pos;
  double sorted[N], sum = 0.0;
  int i, j, used = 0;

  if (dt <= 0.0 || dt > 0.1) return estimate;   /* a stall: not a refresh */
  hist[pos] = dt;
  pos = (pos + 1) % N;
  if (count < N) count++;
  if (count < 8) return estimate = 0.0;
  for (i = 0; i < count; i++)
  {
    double v = hist[i];
    for (j = i; j > 0 && sorted[j - 1] > v; j--) sorted[j] = sorted[j - 1];
    sorted[j] = v;
  }
  for (i = 0; i < count; i++)
    if (hist[i] > sorted[count / 2] * 0.75 && hist[i] < sorted[count / 2] * 1.25) { sum += hist[i]; used++; }
  estimate = sum / used;
  return estimate;
}

int main(int argc, char **argv)
{
  Mode mode = MODE_LAUNCHER;
  Canvas launcher = { launcher_px, LAUNCHER_W, LAUNCHER_H, LAUNCHER_W };
  char *base_path;
  int running = 1;
  Uint64 freq, last;
  double acc = 0.0;
  int tick = 0;
  double refresh = 0.0;      /* measured time between vsynced presents */
  int locked_every = 0;
  int mid_left = 0;          /* 120 FPS: refreshes left to show the in-between frame */

#ifdef HF_UWP
  /* Xbox: B is the "back" button too; keep it from leaving the app. */
  SDL_SetHint(SDL_HINT_WINRT_HANDLE_BACK_BUTTON, "1");
#endif
#ifdef __ANDROID__
  /* Back is the pause / back key, and phones play sideways. */
  SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
  /* "--native-selftest": check that native code can be built and run on
     this machine (used by the Android CI check), then quit. */
  if (argc > 1 && !strcmp(argv[1], "--native-selftest"))
  {
    char msg[300];
    int ok = tcc_build_selftest(msg, sizeof(msg));
    SDL_Log("%s", msg);
    return ok ? 0 : 1;
  }

  if (SDL_Init(SDL_INIT_EVENTS | SDL_INIT_TIMER) < 0)
  {
    fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  settings_load();

  if (!video_open("Sonic the HellFire Saga", settings.fullscreen, settings.vsync))
  {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "HellFire Saga", SDL_GetError(), NULL);
    return 1;
  }
  audio_open(EMU_SAMPLE_RATE);
  controls_init();
#ifdef __ANDROID__
  touch_init(1);
  base_path = SDL_strdup("");   /* the art is inside the APK: relative paths */
#else
  touch_init(0);
  base_path = SDL_GetBasePath();
#endif
  {
    char icon_path[1200];
    Image icon;
    snprintf(icon_path, sizeof(icon_path), "%sassets/icon.png", base_path ? base_path : "./");
    if (image_load(&icon, icon_path)) { video_set_icon(icon.px, icon.w, icon.h); image_free(&icon); }
  }
  launcher_init(base_path ? base_path : "./");
  SDL_free(base_path);

  launcher_refresh_rom();
  if (argc > 1) launcher_offer_rom(argv[1]);
#ifdef HF_UWP
  /* No ROM yet: take one already in the app's storage (an earlier pick, or
     uploaded with the Xbox Device Portal). */
  if (!launcher_rom_ready())
  {
    char local[1100];
    FILE *f;
    uwp_local_rom_path(local, sizeof(local));
    if ((f = hf_fopen(local, "rb")) != NULL) { fclose(f); launcher_offer_rom(local); }
  }
#endif
  SDL_EventState(SDL_DROPFILE, SDL_ENABLE);

  freq = SDL_GetPerformanceFrequency();
  last = SDL_GetPerformanceCounter();

  while (running)
  {
    SDL_Event e;
    Uint64 now;
    double period, dt;
    int every, paced_by_vsync, ran = 0;

    while (SDL_PollEvent(&e))
    {
      MenuAction a = controls_event(&e), touched = touch_event(&e);
      LauncherResult mouse_result = LAUNCH_NONE;
      PauseResult mouse_pause = PAUSE_NONE;

      if (e.type == SDL_QUIT) running = 0;
      if (touched != MENU_NONE && mode == MODE_GAME) a = touched;   /* the pause button */

      /* Phones: the app can be closed any time once it's in the
         background, so pause and save now. */
      if (e.type == SDL_APP_WILLENTERBACKGROUND || e.type == SDL_APP_TERMINATING)
      {
        if (mode == MODE_GAME)
        {
          mode = MODE_PAUSED;
          pause_open();
          audio_pause(1);
        }
        emu_save_sram();
        settings_save();
      }

      if (e.type == SDL_DROPFILE)
      {
        if (mode == MODE_LAUNCHER) launcher_offer_rom(e.drop.file);
        SDL_free(e.drop.file);
      }

      if (a == MENU_FULLSCREEN)
      {
#ifndef __ANDROID__
        settings.fullscreen = !settings.fullscreen;
#endif
        video_set_fullscreen(settings.fullscreen);
        settings_save();
        continue;
      }

      /* Touch screens: a finger dragged up or down scrolls the launcher's
         lists (the soundtrack), like a mouse wheel. */
      if (mode == MODE_LAUNCHER && e.type == SDL_FINGERMOTION)
      {
        static float drag;
        drag += e.tfinger.dy * 16.0f;   /* a row is about a sixteenth of the screen */
        while (drag >= 1.0f)  { launcher_drag(+1); drag -= 1.0f; }
        while (drag <= -1.0f) { launcher_drag(-1); drag += 1.0f; }
      }

      /* The mouse works the launcher and the pause menu. */
      if (mode != MODE_GAME &&
          (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEWHEEL))
      {
        int mx, my, cx, cy, button = 0;
        if (e.type == SDL_MOUSEWHEEL) SDL_GetMouseState(&mx, &my);
        else if (e.type == SDL_MOUSEMOTION) { mx = e.motion.x; my = e.motion.y; }
        else
        {
          mx = e.button.x; my = e.button.y;
          button = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 3 : -1;
        }
        if (button >= 0 && video_to_canvas(mx, my, &cx, &cy))
        {
          if (mode == MODE_LAUNCHER)
            mouse_result = e.type == SDL_MOUSEWHEEL ? launcher_wheel(e.wheel.y) : launcher_mouse(cx, cy, button);
          else if (mode == MODE_PAUSED && e.type != SDL_MOUSEWHEEL)
            mouse_pause = pause_mouse(cx, cy, button, game_w, game_h);
        }
        else if (button == 3 && mode == MODE_LAUNCHER)
          mouse_result = launcher_mouse(-1, -1, 3);   /* right click outside the image: back */
      }

      switch (mode)
      {
        case MODE_LAUNCHER:
          switch (mouse_result != LAUNCH_NONE ? mouse_result : launcher_event(a))
          {
            case LAUNCH_PLAY:
#ifdef __ANDROID__
              /* Building the native code takes a few seconds on a phone. */
              if (launcher_rom_ready())
              {
                gfx_clear(&launcher, RGB(0, 0, 0));
                gfx_text_centered(&launcher, LAUNCHER_W / 2, LAUNCHER_H / 2 - 8, "Loading...", 2, RGB(240, 222, 210));
                video_present(launcher.px, launcher.w, launcher.h, launcher.pitch * 4, SCALE_FIT);
              }
#endif
              if (launcher_rom_ready() && start_game())
              {
                mode = MODE_GAME;
                acc = 0.0;
              }
              break;
            case LAUNCH_QUIT:
              running = 0;
              break;
            case LAUNCH_VIDEO_CHANGED:
              video_set_fullscreen(settings.fullscreen);
              video_set_vsync(settings.vsync);
              break;
#ifdef HF_UWP
            case LAUNCH_PICK_ROM:
              uwp_pick_rom_start();
              break;
#endif
            default:
              break;
          }
          break;

        case MODE_GAME:
          if (a == MENU_PAUSE)
          {
            mode = MODE_PAUSED;
            pause_open();
            audio_pause(1);
          }
          break;

        case MODE_PAUSED:
          switch (mouse_pause != PAUSE_NONE ? mouse_pause : pause_event(a))
          {
            case PAUSE_RESUME:
              mode = MODE_GAME;
              audio_pause(0);
              acc = 0.0;
              break;
            case PAUSE_INVINCIBLE:
              gamefx_set_invincible(settings.invincible);
              break;
            case PAUSE_RESET:
              emu_reset();
              gamefx_reset();
              interp_reset();
              mode = MODE_GAME;
              audio_pause(0);
              acc = 0.0;
              break;
            case PAUSE_EXIT:
              stop_game();
              audio_pause(0);
              audio_clear();
              mode = MODE_LAUNCHER;
              break;
            default:
              break;
          }
          break;
      }
    }

#ifdef HF_UWP
    if (mode == MODE_LAUNCHER)
    {
      char picked[1100];
      int r = uwp_pick_rom_poll(picked, sizeof(picked));
      if (r > 0) launcher_offer_rom(picked);
      else if (r < 0) launcher_set_notice("That file could not be copied. Try another drive or file.");
    }
#endif
    touch_set_playing(mode == MODE_GAME);

    /* Show the mouse pointer in the menus, hide it while playing. */
    {
      static int pointer_shown = -1;
      int want = mode != MODE_GAME;
      if (want != pointer_shown) { SDL_ShowCursor(want ? SDL_ENABLE : SDL_DISABLE); pointer_shown = want; }
    }

    now = SDL_GetPerformanceCounter();
    dt = (double)(now - last) / (double)freq;
    last = now;

    if (mode == MODE_GAME)
    {
      /* The game itself updates ~60 times a second (59.92). With vsync on,
         measure the real time between refreshes (the reported rate is
         rounded and sometimes 0) and, when it divides into a game frame
         (60, 120, 180, 240 Hz...), run one game frame every N refreshes:
         every game frame is then shown for exactly the same time.
         Other rates (75, 144 Hz...) can't divide evenly; there game frames
         are paced by the refresh clock, which spreads the uneven ones out
         as evenly as possible. Without vsync, a high-resolution timer. */
      period = 1.0 / emu_fps();
      every = 0;
      if (settings.vsync)
      {
        /* The median of recent frame times is the refresh time: missed
           refreshes are rare. Some drivers ignore the vsync request; then
           presents return almost at once and we pace with the timer. */
        refresh = measure_refresh(dt);
        if (refresh > 0.0025)
        {
          /* Lock on within 1.5%; once locked, stay unless 4% off. */
          int n = (int)(period / refresh + 0.5);
          double err = SDL_fabs(n * refresh - period) / period;
          if (n >= 1 && n <= 4 && (err < 0.015 || (n == locked_every && err < 0.04))) every = n;
        }
      }
      paced_by_vsync = settings.vsync && refresh > 0.0025;
      locked_every = every;

      if (every)
      {
        /* A late refresh (dt about 2x) means one was missed: catch up. */
        int late = dt > refresh * 1.6 ? (int)(dt / refresh + 0.5) - 1 : 0;
        if (late > 3) late = 3;
        tick += 1 + late;
        while (tick >= every) { run_one_frame(); tick -= every; ran++; }
        acc = 0.0;
      }
      else
      {
        int steps = 0;
        /* With vsync, advance by whole refreshes, not by the jittery
           measured time, so the pattern of frames stays regular. */
        if (paced_by_vsync)
          acc += dt > refresh * 1.6 ? (int)(dt / refresh + 0.5) * refresh : refresh;
        else
          acc += dt;
        if (acc > period * 4) acc = period;   /* after a stall, don't fast-forward */
        while (acc >= period && steps < 4)
        {
          run_one_frame();
          acc -= period;
          steps++;
          ran++;
        }
      }
      /* 120 FPS: a game frame that just ran is shown first as its
         in-between frame, then as itself: for the first half of the
         refreshes it gets (1 of 2 at 120 Hz, 2 of 4 at 240 Hz). Only when
         a refresh comes before the next game frame: a 100 Hz or faster
         screen, or the timer pacing below at half frames. */
      if (ran)
        mid_left = every >= 2 ? every / 2 :
                   (!paced_by_vsync || (every == 0 && refresh < period * 0.75)) ? 1 : 0;
      present_game(dt, settings.fps120 && mid_left > 0);
      if (mid_left > 0) mid_left--;

      if (!paced_by_vsync)
      {
        /* Sleep until the next frame (or half frame at 120) is due. */
        double wait = settings.fps120 ? period / 2 : period - acc;
        if (settings.fps120 && period - acc < wait) wait = period - acc;
        if (wait > 0.002) SDL_Delay((Uint32)((wait - 0.001) * 1000.0));
      }
    }
    else if (mode == MODE_PAUSED)
    {
      Canvas c = snapshot_frame();
      pause_draw(&c);
      video_present_crt(c.px, c.w, c.h, c.w * 4, settings.scale_mode, settings.crt);
      if (!settings.vsync) SDL_Delay(16);
    }
    else
    {
      if (soundtrack_is_open())
      {
        /* The soundtrack player: run the game's sound driver in real time. */
        int steps = 0;
        period = 1.0 / emu_fps();
        acc += dt;
        if (acc > period * 4) acc = period;
        while (acc >= period && steps < 4)
        {
          int n = soundtrack_frame(sound);
          audio_push(sound, n, settings.volume);
          acc -= period;
          steps++;
        }
      }
      launcher_draw(&launcher, SDL_GetTicks());
      video_present(launcher.px, launcher.w, launcher.h, launcher.pitch * 4, SCALE_FIT);
      if (!settings.vsync) SDL_Delay(16);
    }
  }

  soundtrack_close();
  stop_game();
  settings_save();
  launcher_shutdown();
  controls_shutdown();
  audio_close();
  video_close();
  SDL_Quit();
  return 0;
}
