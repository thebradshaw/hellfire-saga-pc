/*
 * interp_check.c - tests the 120 FPS mode's in-between frames (src/interp.c).
 *
 *   hellfire_interp_check <rom> <out_prefix> <extra_columns> <zone> <script> [native]
 *
 * Boots the ROM, jumps to a level (zone word as hex, e.g. 0001), then plays
 * the script: steps like R120 (hold right 120 frames), RC20 (right + jump),
 * DC4 (down + jump: spindash), W60 (wait). Two checks:
 *
 * 1. Level drawing: every pixel of an in-between frame M must be a pixel of
 *    the frame after it (N) or before it (P) at the same place in the level
 *    (plane A or plane B, whichever it belongs to) or at the same place on
 *    the screen. Pixels that fail are counted, split into the edge bands
 *    (where the level scrolls in: the cells taken from P) and the rest
 *    (sprites moving on their own fail here, which is fine). Frames with
 *    the most edge failures are saved as P / M / N strips.
 * 2. Nothing leaks: the same run again with the in-between frames turned
 *    off must give exactly the same game frames, RAM and video memory.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shared.h"
#include "emu.h"
#include "widescreen.h"
#include "gamefx.h"
#include "interp.h"
#include "native.h"

static int16_t audio[4096 * 2];
#define MAXF 4000
#define W 720
#define H 576

typedef struct { uint8 vram[0x10000], vsram[0x80]; uint16 hscb; uint8 mask; } Snap;
static Snap sp, sn;
static uint32_t fp[W * H], fn[W * H], fm[W * H];
static uint8_t bad[W * H];
static uint8_t ramA[0x10000];   /* pixels of M not found: drawn green in the strips */

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
  const uint8_t *b = p; size_t i;
  for (i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
  return h;
}

static void snap(Snap *s)
{
  memcpy(s->vram, vram, sizeof(s->vram)); memcpy(s->vsram, vsram, sizeof(s->vsram));
  s->hscb = hscb; s->mask = hscroll_mask;
}
static int sext10(int v) { return ((v & 0x3FF) ^ 0x200) - 0x200; }
static int hsl(int l) { return l < 0 ? 0 : l >= bitmap.viewport.h ? bitmap.viewport.h - 1 : l; }
static int hs(const Snap *s, int l, int p)
{
  uint32 e = *(const uint32 *)&s->vram[s->hscb + ((hsl(l) & s->mask) << 2)];
  return p ? (int)(e >> 16) : (int)(e & 0xFFFF);
}
static int vs(const Snap *s, int p) { return *(const uint16 *)&s->vsram[p * 2] & 0x3FF; }
static int mid(int n, int o) { int d = sext10(n - o); return (d > 48 || d < -48) ? n : n - d / 2; }

static void save_strip(const char *prefix, int frame, int w, int h)
{
  char path[512];
  FILE *out;
  int x, y, k;
  const uint32_t *src[3] = { fp, fm, fn };
  snprintf(path, sizeof(path), "%s_f%04d.ppm", prefix, frame);
  out = fopen(path, "wb");
  if (!out) return;
  fprintf(out, "P6\n%d %d\n255\n", w, h * 3 + 8);
  for (k = 0; k < 3; k++)
  {
    for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
        uint32_t c = (k == 1 && bad[y * W + x] && !getenv("NOFLAG")) ? 0x00FF00 : src[k][y * W + x];
        unsigned char rgb[3] = { (c >> 16) & 255, (c >> 8) & 255, c & 255 };
        fwrite(rgb, 1, 3, out);
      }
    if (k < 2) for (y = 0; y < 4 * w; y++) { unsigned char m[3] = { 255, 0, 255 }; fwrite(m, 1, 3, out); }
  }
  fclose(out);
}

static uint16_t pad_of(const char *s)
{
  uint16_t p = 0;
  for (; *s && (*s < '0' || *s > '9'); s++)
    switch (*s)
    {
      case 'R': p |= EMU_BTN_RIGHT; break; case 'L': p |= EMU_BTN_LEFT; break;
      case 'U': p |= EMU_BTN_UP; break;    case 'D': p |= EMU_BTN_DOWN; break;
      case 'C': p |= EMU_BTN_C; break;     case 'S': p |= EMU_BTN_START; break;
    }
  return p;
}

static int build_pads(const char *script, uint16_t *pads)
{
  char buf[2048], *step;
  int n = 0, i;
  snprintf(buf, sizeof(buf), "%s", script);
  for (step = strtok(buf, ","); step; step = strtok(NULL, ","))
  {
    const char *d = step;
    uint16_t p = pad_of(step);
    while (*d && (*d < '0' || *d > '9')) d++;
    for (i = 0; i < atoi(d) && n < MAXF; i++)
    {
      /* a held jump is pressed again every 16 frames (spindash revs, hops) */
      uint16_t q = p;
      if ((p & EMU_BTN_C) && (i % 16) >= 8) q &= (uint16_t)~EMU_BTN_C;
      pads[n++] = q;
    }
  }
  return n;
}

static int second, pic_diffs;
static void boot(const char *rom, int extra, int zone, int native)
{
  NativeInfo info;
  int i;
  memset(m68k.dar, 0, sizeof(m68k.dar));
  if (!emu_load(rom, NULL, extra)) { fprintf(stderr, "cannot load %s\n", rom); exit(1); }
  if (extra) widescreen_apply(extra, extra == 13);
  gamefx_fix_rom();
  gamefx_set_tall(extra == 13);
  gamefx_reset();
  if (getenv("NO_HOOKS_SECOND") && second) interp_stop();
  else if (!interp_start()) { fprintf(stderr, "interp_start failed\n"); exit(1); }
  if (native && !native_start(NULL, 0, &info)) { fprintf(stderr, "native_start: %s\n", info.error); exit(1); }
  /* Start until a level runs, then load the zone like the level select */
  for (i = 0; i < 4000 && emu_read_ram8(0xFFE6B8) != 0x04; i++)
  {
    emu_set_pad((i % 120) < 4 ? EMU_BTN_START : 0);
    emu_run_frame(audio);
    gamefx_frame();
  }
  emu_write_ram8(0xFFEAE8, (uint8_t)(zone >> 8));
  emu_write_ram8(0xFFEAE9, (uint8_t)zone);
  emu_write_ram8(0xFFE6B8, 0x84);
  for (i = 0; i < 4000 && (i < 30 || emu_read_ram8(0xFFE6B8) != 0x04); i++) { emu_set_pad(0); emu_run_frame(audio); gamefx_frame(); }
  for (i = 0; i < 120; i++) { emu_set_pad(0); emu_run_frame(audio); gamefx_frame(); }
}

int main(int argc, char **argv)
{
  static uint16_t pads[MAXF];
  static uint32_t hashA[MAXF], hashB[MAXF], pixA[MAXF];
  static int edge_bad[MAXF], other_bad[MAXF], had_mid[MAXF];
  int extra, zone, nf, i, native, w = 0, h = 0, pitch, worst[6] = { -1, -1, -1, -1, -1, -1 };
  long tot_edge = 0, tot_other = 0, tot_px = 0;
  InterpStats st;

  if (argc < 6) { fprintf(stderr, "usage: %s <rom> <out_prefix> <extra_columns> <zone hex> <script> [native]\n", argv[0]); return 2; }
  extra = atoi(argv[3]);
  zone = (int)strtol(argv[4], NULL, 16);
  native = argc > 6 && atoi(argv[6]);
  nf = build_pads(argv[5], pads);
  /* HIDE_SPRITES=1: planes only, so every pixel must be found exactly */
  hf_hide_sprites = getenv("HIDE_SPRITES") != NULL;

  /* run 1: with in-between frames */
  boot(argv[1], extra, zone, native);
  if (extra == 13) emu_set_extra_lines(8, 8);
  for (i = 0; i < nf; i++)
  {
    const uint32_t *px, *m;
    int y, x, mw, mh, mp, top;
    snap(&sp);
    { const uint32_t *f = emu_frame(&w, &h, &pitch); for (y = 0; y < h; y++) memcpy(&fp[y * W], (const uint8_t *)f + y * pitch, w * 4); }
    emu_set_pad(pads[i]);
    emu_run_frame(audio);
    gamefx_frame();
    px = emu_frame(&w, &h, &pitch);
    pixA[i] = fnv(2166136261u, px, (size_t)pitch * h);
    if (getenv("RAMDIFF") && i == atoi(getenv("RAMDIFF"))) memcpy(ramA, work_ram, sizeof(ramA));
    hashA[i] = fnv(fnv(fnv(2166136261u, px, (size_t)pitch * h), work_ram, sizeof(work_ram)), vram, sizeof(vram));
    m = interp_frame(&mw, &mh, &mp);
    if (!m) continue;
    had_mid[i] = 1;
    snap(&sn);
    for (y = 0; y < h; y++) { memcpy(&fn[y * W], (const uint8_t *)px + y * pitch, w * 4); memcpy(&fm[y * W], (const uint8_t *)m + y * mp, w * 4); }
    top = -(int)config.v_extra_lines;
    memset(bad, 0, sizeof(bad));
    for (y = 0; y < h; y++)
    {
      int l = y + top, p;
      int vM[2], xM[2], dvN[2], dvP[2], dxN[2], dxP[2];
      int band_y = 0;
      for (p = 0; p < 2; p++)
      {
        int vn = vs(&sn, p), vp = vs(&sp, p);
        vM[p] = mid(vn, vp);
        xM[p] = mid(hs(&sn, l, p), hs(&sp, l, p));
        dvN[p] = sext10(vM[p] - vn); dvP[p] = sext10(vM[p] - vp);
        dxN[p] = sext10(hs(&sn, l, p) - xM[p]); dxP[p] = sext10(hs(&sp, l, p) - xM[p]);
      }
      band_y = y < abs(dvN[0]) + 16 || y >= h - abs(dvN[0]) - 16;
      if (getenv("DBG_FRAME") && atoi(getenv("DBG_FRAME")) == i && y % 16 == 0)
      {
        InterpStats t; interp_stats(&t); if (y == 0) printf("interp frame %u\n", t.frames);
        int xx;
        printf("y%d A: hsN %d hsP %d M %d vsN %d vsP %d | B: hsN %d hsP %d M %d vsN %d vsP %d | right px M:", y,
               hs(&sn, l, 0) & 0x3FF, hs(&sp, l, 0) & 0x3FF, xM[0] & 0x3FF, vs(&sn, 0), vs(&sp, 0),
               hs(&sn, l, 1) & 0x3FF, hs(&sp, l, 1) & 0x3FF, xM[1] & 0x3FF, vs(&sn, 1), vs(&sp, 1));
        for (xx = w - 6; xx < w; xx++) printf(" %06X", fm[y * W + xx] & 0xFFFFFF);
        printf(" N:");
        for (xx = w - 6; xx < w; xx++) printf(" %06X", fn[y * W + xx] & 0xFFFFFF);
        printf("\n");
      }
      for (x = 0; x < w; x++)
      {
        uint32_t c = fm[y * W + x];
        int ok = c == fn[y * W + x], band;
        for (p = 0; p < 2 && !ok; p++)
        {
          int yn = y + dvN[p], xn = x + dxN[p], yp = y + dvP[p], xp = x + dxP[p];
          if (yn >= 0 && yn < h && xn >= 0 && xn < w && fn[yn * W + xn] == c) ok = 1;
          else if (yp >= 0 && yp < h && xp >= 0 && xp < w && fp[yp * W + xp] == c) ok = 1;
        }
        if (ok) continue;
        bad[y * W + x] = 1;
        band = band_y || x < abs(dxN[0]) + 16 || x >= w - abs(dxN[0]) - 16;
        if (band) edge_bad[i]++; else other_bad[i]++;
      }
    }
    tot_edge += edge_bad[i]; tot_other += other_bad[i]; tot_px += (long)w * h;
    if (getenv("LIST_BAD") && edge_bad[i] + other_bad[i] >= atoi(getenv("LIST_BAD")))
    {
      printf("frame %d: %d edge, %d other\n", i, edge_bad[i], other_bad[i]);
      save_strip(argv[2], i, w, h);
    }
    {
      int k, j;
      for (k = 0; k < 6; k++)
        if (worst[k] < 0 || edge_bad[i] > edge_bad[worst[k]])
        {
          for (j = 5; j > k; j--) worst[j] = worst[j - 1];
          worst[k] = i;
          if (edge_bad[i] > 0) save_strip(argv[2], i, w, h);
          break;
        }
    }
    if (getenv("DUMP_EVERY") && i % atoi(getenv("DUMP_EVERY")) == 0) save_strip(argv[2], i, w, h);
  }
  interp_stats(&st);
  printf("frames %u, in-between %u, cuts %u, shakes %u, other %u (art %u, registers %u, unseen cells %u); objects matched %u, pieces moved %u, unmatched %u\n",
         st.frames, st.made, st.snaps, st.shakes, st.other, st.art, st.regs, st.missing, st.groups_matched, st.pieces_moved, st.pieces_still);
  printf("in-between frames cost %.3f ms per game frame\n", st.frames ? st.seconds * 1000.0 / st.frames : 0.0);
  printf("pixels not found in P or N: edge bands %ld, elsewhere %ld (of %ld)\n", tot_edge, tot_other, tot_px);
  printf("worst edge frames:");
  for (i = 0; i < 6; i++) if (worst[i] >= 0) printf(" %d(%d/%d)", worst[i], edge_bad[worst[i]], other_bad[worst[i]]);
  printf("\n");
  {
    uint16_t sx = emu_read_ram16(0xFFCFCC), sy = emu_read_ram16(0xFFCFD0);
    printf("zone %04X camera %d,%d mode %02X\n", emu_read_ram16(0xFFEAE8), sx, sy, emu_read_ram8(0xFFE6B8));
  }
  emu_unload();

  if (getenv("SKIP_LEAK")) return 0;
  /* run 2: the same, with the in-between frames not drawn
     (NO_HOOKS_SECOND=1: without the sprite hooks either, which only
     matches if the hooks don't change the game's own timing) */
  second = 1;
  boot(argv[1], extra, zone, native);
  if (extra == 13) emu_set_extra_lines(8, 8);
  hf_frame_hook = NULL;
  for (i = 0; i < nf; i++)
  {
    const uint32_t *px;
    emu_set_pad(pads[i]);
    emu_run_frame(audio);
    gamefx_frame();
    px = emu_frame(&w, &h, &pitch);
    hashB[i] = fnv(fnv(fnv(2166136261u, px, (size_t)pitch * h), work_ram, sizeof(work_ram)), vram, sizeof(vram));
    if (getenv("RAMDIFF") && i == atoi(getenv("RAMDIFF")))
    {
      int a, n = 0;
      for (a = 0; a < 0x10000 && n < 24; a++)
        if (ramA[a] != work_ram[a]) { printf("RAM %04X: %02X vs %02X\n", a ^ 1, ramA[a], work_ram[a]); n++; }
    }
    if (getenv("NO_HOOKS_SECOND") && pixA[i] != fnv(2166136261u, px, (size_t)pitch * h))
    {
      static int shown_;
      if (shown_++ < 5) printf("picture differs at frame %d\n", i);
      pic_diffs++;
    }
  }
  emu_unload();
  if (getenv("NO_HOOKS_SECOND"))
  {
    printf("without the hooks: %d of %d pictures differ, last frame %s\n", pic_diffs, nf, hashA[nf - 1] == hashB[nf - 1] ? "identical" : "different");
    return 0;
  }
  for (i = 0; i < nf; i++)
    if (hashA[i] != hashB[i]) { printf("LEAK: frame %d differs with in-between frames on\n", i); return 1; }
  printf("no leak: %d game frames identical with and without in-between frames\n", nf);
  return 0;
}
