/*
 * interp.c - experimental 120 FPS mode (see interp.h).
 *
 * How the in-between frame M (between game frames P and N) is drawn:
 *
 * - It is drawn right after N's last line, with the core's own line
 *   renderer, so it uses N's tiles, palettes and animation frames. Only
 *   positions change: nothing in the game runs more often.
 * - Scroll: every line's horizontal and vertical scroll go halfway back
 *   from N to P (rounded toward N, the same way for planes and sprites, so
 *   things standing on the level stay on it).
 * - Level edges: the planes are only 512x256 pixels and the game writes
 *   the rows and columns coming into view while the picture is drawn (in
 *   the 240-line mode there is no spare row at all). So while each real
 *   line is drawn, the plane cells it shows are copied as they were. M's
 *   cells come from those copies: N's, or P's where N didn't show that part
 *   of the level, and only for the same place in the level (the plane
 *   wraps). Video memory is used only for a cell of a row N showed.
 * - Sprites: hooks in the game's sprite builder log which object drew which
 *   sprite pieces, and where the object was on screen. Each object's pieces
 *   all move by the object's own half step, so pieces of an animation frame
 *   stay together. Pieces no object drew (rings, the HUD) are matched to
 *   P's pieces with the same tiles that either stayed put or moved with the
 *   camera. The hooks' 68000 time is given back, so the game runs the same.
 * - Palette changes down the picture (water) move with the level when they
 *   did between P and N; the window plane (text boxes) is drawn as shown.
 * - No in-between frame when the camera jumps (a cut, a respawn) or shakes
 *   (back and forth on consecutive frames, as when a boss is hit), when the
 *   video registers changed during the picture, when tile art on screen was
 *   being written during it, or when M would show a part of the level
 *   neither frame showed: the game frame is shown twice instead, as before.
 */
#include <time.h>
#include "shared.h"
#include "interp.h"

extern uint32 *const hf_pixel;      /* USE_32BPP_RENDERING: 32-bit pixels */
extern uint8 *const hf_spr_ovr;

#define BITMAP_W 720
#define BITMAP_H 576

#define LINE0     64          /* line_pal index of line 0 (extra lines go above) */
#define MAX_LINES 384
#define MAX_SPR   80
#define MAX_GROUPS 128
#define SNAP      48          /* a bigger jump in one frame is a cut, not motion */

/* ---- hooks in the game's sprite builder --------------------------------- */

/* The builder (0x1BD8) walks the 8 priority lists; per object it marks it
   drawn with ori.b #$80,4(a0) (0x1C84, and 0x1D8A for multi-part objects)
   and writes its pieces from a6 into the sprite table in RAM ($C5C6),
   which the vertical blank copies to the video chip. */
#define SITE_OBJ1   0x1C84u
#define SITE_OBJ2   0x1D8Au
#define SITE_END    0x1CC4u      /* cmpi.w #$300,($EAE8).w, after the lists */
#define SPRITE_RAM  0xC5C6u
#define HOOK_CODE   0x3F0800u    /* free ROM space (0xFF), past widescreen.c's */
#define LOG_BANK    0x3F         /* the hooks write their log here ...       */
#define LOG_ADDR    0x3FFF00u    /* ... and a handler catches the writes     */

static const uint8_t obj_site_bytes[6] = { 0x00, 0x28, 0x00, 0x80, 0x00, 0x04 };   /* ori.b #$80,4(a0) */
static const uint8_t end_site_bytes[6] = { 0x0C, 0x78, 0x03, 0x00, 0xEA, 0xE8 };   /* cmpi.w #$300,($EAE8).w */

#define ABS_L(a) (uint8_t)((a) >> 24), (uint8_t)((a) >> 16), (uint8_t)((a) >> 8), (uint8_t)(a)

static const uint8_t hook_obj[] = {
  0x00, 0x28, 0x00, 0x80, 0x00, 0x04,        /* ori.b  #$80,4(a0)   (what it replaced) */
  0x33, 0xD0, ABS_L(LOG_ADDR + 2),           /* move.w (a0),LOG+2   object id          */
  0x33, 0xC0, ABS_L(LOG_ADDR + 4),           /* move.w d0,LOG+4     screen x           */
  0x33, 0xC1, ABS_L(LOG_ADDR + 6),           /* move.w d1,LOG+6     screen y           */
  0x33, 0xCE, ABS_L(LOG_ADDR + 8),           /* move.w a6,LOG+8     first piece        */
  0x33, 0xC8, ABS_L(LOG_ADDR + 0),           /* move.w a0,LOG+0     object: commit     */
  0x4E, 0x75                                  /* rts (the game tests d7 next)           */
};
static const uint8_t hook_end[] = {
  0x33, 0xCE, ABS_L(LOG_ADDR + 10),          /* move.w a6,LOG+10    end of the lists   */
  0x0C, 0x78, 0x03, 0x00, 0xEA, 0xE8,        /* cmpi.w #$300,($EAE8).w (replaced)       */
  0x4E, 0x75                                  /* rts: keeps the compare's flags          */
};
#define HOOK_OBJ (HOOK_CODE)
#define HOOK_END (HOOK_CODE + 0x40)

typedef struct
{
  uint16 obj;            /* object's RAM address */
  uint8  id;             /* object id byte */
  int16  x, y;           /* where the builder put it on screen */
  uint8  first, end;     /* its pieces in the sprite table */
} Group;

typedef struct
{
  int    ngroups;
  Group  g[MAX_GROUPS];
  int    npieces;
  uint16 pieces[MAX_SPR][4];   /* the table as the builder left it */
} Build;

static Build builds[4];         /* the last few finished builds */
static int   build_next;
static Build cur;
static int   building;
static uint16 log_id, log_x, log_y, log_a6;

/* The hooks' own 68000 time, given back as they finish: the game runs
   exactly as fast as without them, so this mode can't add slowdown. */
static int refund_obj, refund_end;

static int piece_index(uint16 a6)
{
  int i = ((int)a6 - (int)SPRITE_RAM) / 8;
  return i < 0 ? 0 : i > MAX_SPR ? MAX_SPR : i;
}

static uint16 ram16(uint32 a) { return (uint16)((READ_BYTE(work_ram, a & 0xFFFF) << 8) | READ_BYTE(work_ram, (a + 1) & 0xFFFF)); }

static void log_w16(unsigned int address, unsigned int data)
{
  if ((address & 0xFFFF00) != (LOG_ADDR & 0xFFFF00)) return;   /* other writes: ignored, as before */
  switch (address & 0xFF)
  {
    case 2: log_id = (uint16)data; break;
    case 4: log_x  = (uint16)data; break;
    case 6: log_y  = (uint16)data; break;
    case 8: log_a6 = (uint16)data; break;
    case 0:
      m68k.cycles -= refund_obj;
      if (!building) { cur.ngroups = 0; building = 1; }
      if (cur.ngroups < MAX_GROUPS)
      {
        Group *g = &cur.g[cur.ngroups++];
        g->obj = (uint16)data; g->id = (uint8)(log_id >> 8);
        g->x = (int16)log_x; g->y = (int16)log_y;
        g->first = g->end = (uint8)piece_index(log_a6);
      }
      break;
    case 10:
    {
      int i, k, end = piece_index((uint16)data);
      m68k.cycles -= refund_end;
      if (!building) cur.ngroups = 0;
      for (i = 0; i < cur.ngroups; i++)
      {
        int e = i + 1 < cur.ngroups ? cur.g[i + 1].first : end;
        cur.g[i].end = (uint8)(e < cur.g[i].first ? cur.g[i].first : e);
      }
      cur.npieces = end;
      for (i = 0; i < end; i++)
        for (k = 0; k < 4; k++) cur.pieces[i][k] = ram16(SPRITE_RAM + i * 8 + k * 2);
      builds[build_next] = cur;
      build_next = (build_next + 1) & 3;
      building = 0;
      break;
    }
  }
}

/* ---- state ---------------------------------------------------------------- */

static int active;
static uint32_t midbuf[BITMAP_W * BITMAP_H];
static int mid_ok;
static InterpStats stats;

/* ---- what each frame showed ------------------------------------------------ */

/* Logged while the real frame is drawn, line by line: the game can change
   video memory while the picture is being drawn (the level's new rows are
   written during its frame), so the end-of-frame state isn't what was
   shown. Each plane cell that a line showed is kept as it was then. */
#define MAX_CELLS 4096         /* a plane: 64x64 or 128x32 cells at most */

typedef struct
{
  int    valid;
  int    top, bot, w;
  int    xs[2][MAX_LINES];     /* horizontal scroll each line used (planes A, B) */
  int    vs[2][MAX_LINES];     /* vertical scroll each line used */
  uint8  drawn[MAX_LINES];
  uint8  art_changed[0x800];   /* tiles written while the picture was drawn */
  int    regs_changed;         /* video registers changed during the picture */
  uint8  regs[0x20];           /* as the first line had them */
  uint16 cell[2][MAX_CELLS];   /* plane cells as they were shown */
  uint8  shown[2][MAX_CELLS];  /* ... and which ones were */
  int16  at[2][MAX_CELLS];     /* ... and where in the level (line + scroll) */
  uint16 win[32][128];         /* the window plane's rows (text boxes) as shown */
  uint8  win_shown[32];
  uint8  row_shown[2][128];    /* plane rows with any cell shown ... */
  int16  row_at[2][128];       /* ... and where in the level */
  uint32 pal[MAX_LINES][0x100];/* the palette each line used (water) */
} Shown;

static Shown shown_a, shown_b;
static Shown *cur_shown = &shown_a, *old_shown = &shown_b;

/* The previous frame's sprites and video registers. */
static struct
{
  int    valid;
  uint8  satv[MAX_SPR * 8];  /* its sprite table in video memory */
  uint8  sat[0x400];         /* and the chip's copy of Y, size and link */
  uint8  vsram[0x80];
  uint8  reg[0x20];
  uint16 hscb, ntab, ntbb, satb;
  int    dx, dy;             /* its own camera step, for the shake test */
  Build  build;              /* which object drew which piece */
  int    has_build;
} prev;

static int sext10(int v) { return ((v & 0x3FF) ^ 0x200) - 0x200; }
static int half(int d)   { return d / 2; }    /* toward zero: the same for both directions */
static int iabs(int v)   { return v < 0 ? -v : v; }

static int hs_line(int line)   /* the scroll table line a picture line uses */
{
  return line < 0 ? 0 : line >= bitmap.viewport.h ? bitmap.viewport.h - 1 : line;
}

static int plane_cells(void) { return (playfield_col_mask + 1) * 2; }

/* The scroll a line uses, as the core's renderer works it out. */
static void line_scroll(int line, int *xs, int *vs)
{
  uint32 h = *(uint32 *)&vram[(hscb + ((hs_line(line) & hscroll_mask) << 2)) & 0xFFFF];
  int extra = config.h40_extra_columns * 4;
  xs[0] = (int)(h & 0x3FF) + extra;
  xs[1] = (int)((h >> 16) & 0x3FF) + extra;
  vs[0] = *(uint16 *)&vsram[0] & 0x3FF;
  vs[1] = *(uint16 *)&vsram[2] & 0x3FF;
}

/* The plane cells a picture line reads, as the core's renderer works them
   out (render_bg_m5 and, with 2-cell vertical scroll, render_bg_m5_vs):
   for each, its address in video memory, its index in a Shown, and the
   place in the level (line + vertical scroll) it is shown for. */
typedef struct { uint16 addr; uint16 k; int16 place; } LineCell;

static int line_cells(int p, int line, LineCell *out)
{
  uint32 h = *(uint32 *)&vram[(hscb + ((hs_line(line) & hscroll_mask) << 2)) & 0xFFFF];
  int w = bitmap.viewport.w, cells = plane_cells();
  int colmode = (reg[11] & 4) != 0;
  int xs = (int)((p ? (h >> 16) : h) & 0x3FF) + config.h40_extra_columns * 4;
  int shift = xs & 15, ncols = colmode ? w >> 4 : (w + 15) >> 4;
  int index0 = playfield_col_mask + 1 - ((xs >> 4) & playfield_col_mask);
  uint16 nt = p ? ntbb : ntab;
  int j, half_, n = 0;
  for (j = shift ? -1 : 0; j < ncols; j++)
  {
    int pair = (index0 + j) & playfield_col_mask, v, vline, r;
    if (!colmode)
    {
      v = *(uint16 *)&vsram[p * 2] & 0x3FF;
      vline = (p && line < 0 && v + line < 0 && v < 16) ? 0 : line + v;
    }
    else if (j < 0)
    {
      /* the partly shown left column: the core's H40 rule */
      v = (reg[12] & 1) ? (*(uint16 *)&vsram[76 + p * 2] & *(uint16 *)&vsram[78 - p * 2]) & 0x3FF : 0;
      vline = line + v;
    }
    else
    {
      int col = j - config.h40_extra_columns / 4;
      col = col < 0 ? 0 : col > 19 ? 19 : col;
      v = *(uint16 *)&vsram[col * 4 + p * 2] & 0x3FF;
      vline = line + v;
    }
    r = (vline & playfield_row_mask) >> 3;
    if ((r + 1) * cells > MAX_CELLS) continue;
    for (half_ = 0; half_ < 2; half_++)
    {
      int sx = 16 * j + shift + 8 * half_;
      if (sx >= w || sx + 8 <= 0) continue;
      out[n].k = (uint16)(r * cells + pair * 2 + half_);
      out[n].addr = (uint16)((nt + ((r << playfield_shift) & 0x1FC0) + (pair * 2 + half_) * 2) & 0xFFFF);
      out[n].place = (int16)(line + v);
      n++;
    }
  }
  return n;
}

static void note_art(Shown *s)
{
  int i;
  for (i = 0; i < bg_list_index; i++) s->art_changed[bg_name_list[i] & 0x7FF] = 1;
}

/* The registers that change what a line shows (not the auto-increment,
   the DMA or the interrupt counter, which the game changes all the time). */
static int regs_differ(const uint8 *a)
{
  static const uint8 which[] = { 0, 1, 2, 3, 4, 5, 7, 11, 12, 13, 16, 17, 18 };
  size_t i;
  for (i = 0; i < sizeof(which); i++) if (a[which[i]] != reg[which[i]]) return 1;
  return 0;
}

static void on_line(int line)
{
  static LineCell lc[2 * 64 + 8];
  Shown *s = cur_shown;
  int i = line + LINE0, p, xs[2], vs[2];
  if (i < 0 || i >= MAX_LINES) return;
  /* tile art written since the last line: the lines already drawn showed
     other art than video memory holds now */
  if (bg_list_index && line > -(int)config.v_extra_lines) note_art(s);
  /* registers (plane addresses, display, scroll modes): a split screen */
  if (line == -(int)config.v_extra_lines) memcpy(s->regs, reg, sizeof(s->regs));
  else if (regs_differ(s->regs))
  {
    s->regs_changed = 1;
  }
  memcpy(s->pal[i], hf_pixel, sizeof(s->pal[i]));
  line_scroll(line, xs, vs);
  for (p = 0; p < 2; p++)
  {
    int n = line_cells(p, line, lc), m;
    s->xs[p][i] = xs[p];
    s->vs[p][i] = vs[p];
    for (m = 0; m < n; m++)
    {
      int k = lc[m].k;
      if (s->shown[p][k]) continue;
      s->shown[p][k] = 1;
      s->cell[p][k] = *(uint16 *)&vram[lc[m].addr];
      s->at[p][k] = lc[m].place;
      if (!s->row_shown[p][k / plane_cells()])
      {
        s->row_shown[p][k / plane_cells()] = 1;
        s->row_at[p][k / plane_cells()] = lc[m].place;
      }
    }
  }
  /* the window plane: text boxes are typed out while the picture is drawn */
  {
    int wr = hs_line(line) >> 3, wbytes = 64 << (reg[12] & 1);
    if (wr < 32 && !s->win_shown[wr])
    {
      memcpy(s->win[wr], &vram[(ntwb | (wr << (6 + (reg[12] & 1)))) & 0xFFFF], wbytes);
      s->win_shown[wr] = 1;
    }
  }
  s->drawn[i] = 1;
}

/* The build whose pieces are the sprite table now in video memory. */
static const Build *find_build(void)
{
  int n, b;
  for (n = 0; n < 4; n++)
  {
    const Build *bd = &builds[(build_next - 1 - n) & 3];
    int ok = bd->ngroups > 0;
    for (b = 0; ok && b < bd->ngroups; b++)
    {
      int i, k;
      for (i = bd->g[b].first; ok && i < bd->g[b].end; i++)
        for (k = 0; k < 4; k++)
          if (*(uint16 *)&vram[(satb + i * 8 + k * 2) & 0xFFFF] != bd->pieces[i][k]) { ok = 0; break; }
    }
    if (ok) return bd;
  }
  return NULL;
}

/* ---- the in-between frame ------------------------------------------------- */

typedef struct { int16 x, y; } Pos;

/* Halfway from N back to P, for a 10-bit scroll value; N if it jumped. */
static int mid10(int n, int o)
{
  int d = sext10(n - o);
  return iabs(d) > SNAP ? n : ((n & ~0x3FF) | ((n - half(d)) & 0x3FF));
}

static void move_sprites(int camx, int camy)
{
  const Build *bn = find_build();
  const Build *bp = prev.has_build ? &prev.build : NULL;
  int8 group_of[MAX_SPR];
  Pos  delta[MAX_GROUPS];
  uint8 has_delta[MAX_GROUPS];
  int link = 0, count = 0, g, i;
  uint16 *q = (uint16 *)sat;
  uint16 *v = (uint16 *)&vram[satb];
  const uint16 *qp = (const uint16 *)prev.sat;
  const uint16 *vp = (const uint16 *)prev.satv;

  memset(group_of, -1, sizeof(group_of));
  memset(has_delta, 0, sizeof(has_delta));
  if (bn)
  {
    for (g = 0; g < bn->ngroups && g < 127; g++)
    {
      for (i = bn->g[g].first; i < bn->g[g].end && i < MAX_SPR; i++) group_of[i] = (int8)g;
      if (!bp) continue;
      for (i = 0; i < bp->ngroups; i++)
        if (bp->g[i].obj == bn->g[g].obj && bp->g[i].id == bn->g[g].id)
        {
          int dx = (int16)(bn->g[g].x - bp->g[i].x), dy = (int16)(bn->g[g].y - bp->g[i].y);
          if (iabs(dx) <= SNAP && iabs(dy) <= SNAP)
          {
            delta[g].x = (int16)dx; delta[g].y = (int16)dy; has_delta[g] = 1;
            stats.groups_matched++;
          }
          break;
        }
    }
  }

  /* walk N's sprite list in link order, like the video chip */
  do
  {
    int idx = link >> 2, dx = 0, dy = 0, moved = 0;
    if (idx >= MAX_SPR) break;
    g = group_of[idx];
    if (g >= 0)
    {
      if (has_delta[g]) { dx = delta[g].x; dy = delta[g].y; moved = 1; }
    }
    else
    {
      /* no object: the same tiles in P, still or moved with the camera */
      int ny = q[link] & 0x3FF, nx = v[link + 3], plink = 0, pc = 0;
      do
      {
        if (vp[plink + 2] == v[link + 2] && ((qp[plink + 1] ^ q[link + 1]) & 0x0F00) == 0)
        {
          int px = vp[plink + 3], py = qp[plink] & 0x3FF;
          if (px == nx && py == ny) { moved = 1; dx = dy = 0; break; }
          if ((int16)(nx - px) == camx && sext10(ny - py) == camy) { moved = 1; dx = camx; dy = camy; break; }
        }
        plink = (qp[plink + 1] & 0x7F) << 2;
      }
      while (plink && plink < MAX_SPR * 4 && ++pc < MAX_SPR);
    }
    if (moved && (dx || dy))
    {
      int nx = (int16)(v[link + 3] - half(dx));
      int ny = ((q[link] & 0x3FF) - half(dy)) & 0x3FF;
      if ((nx & 0x1FF) == 0) nx++;           /* X 0 would mask the line's sprites */
      v[link + 3] = (uint16)nx;
      q[link] = (uint16)((q[link] & 0xFC00) | ny);
      v[link]  = q[link];
      stats.pieces_moved++;
    }
    else if (!moved) stats.pieces_still++;
    link = (q[link + 1] & 0x7F) << 2;
  }
  while (link && link < bitmap.viewport.w && ++count < MAX_SPR);
}

/* The plane is only 256 lines tall: when the camera moves fast enough,
   one plane row can be the top of one picture and the bottom of the other.
   Was cell k shown for the same place in the level as now? */
static int same_place(int place, const Shown *s, int p, int k)
{
  return iabs(sext10(place - s->at[p][k])) < 128;
}

/* The lines where the palette starts to change (up to 9; 9 means more).
   A change written over a few lines in a row counts once. */
static int pal_changes(const Shown *s, int top, int bot, int *at)
{
  int l, n = 0, last = -1000;
  for (l = top + 1; l < bot && n < 9; l++)
  {
    int li = l + LINE0;
    if (li > 0 && li < MAX_LINES && s->drawn[li] && s->drawn[li - 1] &&
        memcmp(s->pal[li], s->pal[li - 1], 0x40 * sizeof(uint32)) != 0)
    {
      if (l != last + 1)
      {
        if (n < 8) at[n] = l;
        n++;
      }
      last = l;
    }
  }
  return n;
}

static int build_mid(int top, int bot)
{
  static uint8  save_hs[0x400], save_vsram[0x80], save_sat[0x400], save_satv[MAX_SPR * 8];
  static uint32 save_pal[0x100];
  static uint8  done[256];
  static LineCell lc[2 * 64 + 8], saved[4 * 64 + 16];
  static uint8  save_win[256];
  const Shown *sn = cur_shown, *sp = old_shown;
  uint16 save_status = status;
  uint8  save_ovr = *hf_spr_ovr;
  uint8 *save_data = bitmap.data;
  int extra = config.h40_extra_columns * 4;
  int ref = bitmap.viewport.h / 2 + LINE0;
  int colmode = (reg[11] & 4) != 0;     /* 2-cell vertical scroll: not moved vertically */
  int missing = 0, art = 0, cells = plane_cells(), pal_moves;
  int dxA, dyA, l, i, p, hs_len;

  if (!sn->drawn[ref] || !sp->drawn[ref] || sn->regs_changed)
  {
    stats.other++;
    if (sn->regs_changed) stats.regs++;
    return 0;
  }
  /* a sprite whose tiles were being written while N was drawn */
  {
    const uint16 *q = (const uint16 *)sat, *v = (const uint16 *)&vram[satb];
    int link = 0, count = 0;
    do
    {
      int size = (q[link + 1] >> 8) & 0x0F, n = ((size >> 2) + 1) * ((size & 3) + 1), t;
      for (t = 0; t < n; t++)
        if (sn->art_changed[(v[link + 2] + t) & 0x7FF]) { stats.other++; stats.art++; return 0; }
      link = (q[link + 1] & 0x7F) << 2;
    }
    while (link && link < bitmap.viewport.w && ++count < MAX_SPR);
  }

  /* the camera step, from the foreground plane in the middle of the picture */
  dxA = sext10(sn->xs[0][ref] - sp->xs[0][ref]);
  dyA = colmode ? 0 : sext10(sn->vs[0][ref] - sp->vs[0][ref]);
  if (iabs(dxA) > SNAP || iabs(dyA) > SNAP) { stats.snaps++; prev.dx = prev.dy = 0; return 0; }
  if ((dxA * prev.dx < 0 && iabs(dxA) >= 2 && iabs(prev.dx) >= 2) ||
      (dyA * prev.dy < 0 && iabs(dyA) >= 2 && iabs(prev.dy) >= 2))
  {
    stats.shakes++; prev.dx = dxA; prev.dy = dyA; return 0;
  }
  prev.dx = dxA; prev.dy = dyA;

  /* ---- scroll: halfway back to P ---- */
  hs_len = 0x10000 - hscb < (int)sizeof(save_hs) ? 0x10000 - hscb : (int)sizeof(save_hs);
  memcpy(save_hs, &vram[hscb], hs_len);
  memset(done, 0, sizeof(done));
  for (l = top; l < bot; l++)
  {
    int e = hs_line(l) & hscroll_mask, li = l + LINE0;
    uint16 *dst = (uint16 *)&vram[(hscb + (e << 2)) & 0xFFFF];
    if (li < 0 || li >= MAX_LINES || done[e] || !sn->drawn[li] || !sp->drawn[li]) continue;
    for (p = 0; p < 2; p++)
      dst[p] = (uint16)((dst[p] & 0xFC00) | (mid10(sn->xs[p][li] - extra, sp->xs[p][li] - extra) & 0x3FF));
    done[e] = 1;
  }
  memcpy(save_vsram, vsram, sizeof(save_vsram));
  if (colmode)
    for (i = 0; i < 0x40; i++)
    {
      uint16 *v = (uint16 *)&vsram[i * 2];
      *v = (uint16)mid10(*v, *(uint16 *)&prev.vsram[i * 2]);
    }

  /* ---- sprites: each object's pieces move by its own half step ---- */
  memcpy(save_sat, sat, sizeof(save_sat));
  memcpy(save_satv, &vram[satb], sizeof(save_satv));
  move_sprites(dxA, -dyA);     /* a world-fixed piece moves like the foreground */

  /* Palette changes down the picture: do they move with the level (a water
     line, mid-way between P and N) or stay on the screen (a text box's
     colour bands)? */
  {
    int splits_n[8], splits_p[8], nn = pal_changes(sn, top, bot, splits_n), np = pal_changes(sp, top, bot, splits_p);
    pal_moves = nn > 0 && nn == np && nn <= 8;
    for (i = 0; pal_moves && i < nn; i++) pal_moves = iabs(splits_n[i] - splits_p[i] + dyA) <= 1;
    /* one change only (P's may have been off screen): a water line */
    if (nn == 1 && np <= 1) pal_moves = 1;
  }

  /* ---- draw it, line by line ---- */
  hf_line_hook = NULL;
  memcpy(save_pal, hf_pixel, sizeof(save_pal));
  bitmap.data = (uint8 *)midbuf;
  parse_satb(top - 1);
  for (l = top; l < bot; l++)
  {
    int nsaved;
    int li = l + LINE0, xs[2], vs[2], src;

    /* the vertical scroll can change during the picture: halfway, per line */
    if (!colmode && li >= 0 && li < MAX_LINES && sn->drawn[li])
      for (p = 0; p < 2; p++)
      {
        uint16 *v = (uint16 *)&vsram[p * 2];
        int m = sp->drawn[li] ? mid10(sn->vs[p][li], sp->vs[p][li]) : sn->vs[p][li];
        *v = (uint16)((save_vsram[p * 2] | (save_vsram[p * 2 + 1] << 8)) & 0xFC00) | (uint16)(m & 0x3FF);
      }
    line_scroll(l, xs, vs);
    /* the palette N used where this line's part of the level was: a water
       line moves with the level. Other palette changes down the picture
       (a text box's colour bands) stay where they are on the screen. */
    src = li;
    if (pal_moves) src = l + sext10(vs[0] - (li >= 0 && li < MAX_LINES ? sn->vs[0][li] : vs[0])) + LINE0;
    if (src >= 0 && src < MAX_LINES && sn->drawn[src]) memcpy(hf_pixel, sn->pal[src], sizeof(save_pal));
    else if (li >= 0 && li < MAX_LINES && sn->drawn[li]) memcpy(hf_pixel, sn->pal[li], sizeof(save_pal));

    /* the level cells as N showed them; those N didn't show, as P did */
    nsaved = 0;
    for (p = 0; p < 2; p++)
    {
      int n = line_cells(p, l, lc), m;
      for (m = 0; m < n; m++)
      {
        int k = lc[m].k;
        uint16 *dst = (uint16 *)&vram[lc[m].addr];
        saved[nsaved].addr = lc[m].addr; saved[nsaved].k = *dst; nsaved++;
        if (sn->shown[p][k] && same_place(lc[m].place, sn, p, k)) *dst = sn->cell[p][k];
        else if (sp->shown[p][k] && same_place(lc[m].place, sp, p, k)) *dst = sp->cell[p][k];
        else if (sn->row_shown[p][k / cells] && iabs(sext10(lc[m].place - sn->row_at[p][k / cells])) < 128)
          ;   /* N showed this row of the level, just not this cell (the edge
                 of a 2-cell scroll column): video memory has it */
        else missing++;   /* on screen, but neither frame showed it */
        if (sn->art_changed[*dst & 0x7FF]) art++;   /* its tile was being written */
      }
    }

    {
      int wr = hs_line(l) >> 3, wbytes = 64 << (reg[12] & 1), c;
      uint32 wat = (ntwb | (wr << (6 + (reg[12] & 1)))) & 0xFFFF;
      if (wr < 32 && sn->win_shown[wr])
      {
        memcpy(save_win, &vram[wat], wbytes);
        memcpy(&vram[wat], sn->win[wr], wbytes);
        for (c = 0; c < wbytes / 2; c++) if (sn->art_changed[sn->win[wr][c] & 0x7FF]) art++;
      }
      else wr = -1;

      render_line(l);

      if (wr >= 0) memcpy(&vram[wat], save_win, wbytes);
    }

    while (nsaved--) *(uint16 *)&vram[saved[nsaved].addr] = saved[nsaved].k;
  }

  /* put everything back exactly as N left it */
  bitmap.data = save_data;
  memcpy(hf_pixel, save_pal, sizeof(save_pal));
  memcpy(&vram[satb], save_satv, sizeof(save_satv));
  memcpy(sat, save_sat, sizeof(save_sat));
  memcpy(vsram, save_vsram, sizeof(save_vsram));
  memcpy(&vram[hscb], save_hs, hs_len);
  status = save_status;
  *hf_spr_ovr = save_ovr;
  hf_line_hook = on_line;

  /* Part of the level neither frame showed (the top of a level in the
     240-line mode, a cut on some lines): nothing to show there that is
     certainly right, so show the game frame twice instead. */
  if (missing || art) { stats.other++; if (missing) stats.missing++; else stats.art++; return 0; }
  return 1;
}

static void on_frame(void)
{
  int top = -(int)config.v_extra_lines;
  int bot = bitmap.viewport.h + config.v_extra_below;
  int same = prev.valid && old_shown->valid && (reg[1] & 0x40) && (reg[12] & 0x81) == 0x81 &&
             prev.hscb == hscb && prev.ntab == ntab && prev.ntbb == ntbb && prev.satb == satb &&
             prev.reg[16] == reg[16] && prev.reg[11] == reg[11] && prev.reg[12] == reg[12] &&
             old_shown->w == bitmap.viewport.w && !interlaced;

  clock_t t0 = clock();
  stats.frames++;
  mid_ok = 0;
  if (bg_list_index) note_art(cur_shown);
  cur_shown->top = top; cur_shown->bot = bot; cur_shown->w = bitmap.viewport.w;
  cur_shown->valid = (reg[1] & 0x40) != 0;
  if (same)
  {
    mid_ok = build_mid(top, bot);
    if (mid_ok) stats.made++;
  }
  else
  {
    stats.other++;
    prev.dx = prev.dy = 0;
  }

  /* N becomes the previous frame */
  memcpy(prev.satv, &vram[satb], sizeof(prev.satv));
  memcpy(prev.sat, sat, sizeof(prev.sat));
  memcpy(prev.vsram, vsram, sizeof(prev.vsram));
  memcpy(prev.reg, reg, sizeof(prev.reg));
  prev.hscb = hscb; prev.ntab = ntab; prev.ntbb = ntbb; prev.satb = satb;
  prev.valid = (reg[1] & 0x40) != 0;
  {
    const Build *b = find_build();
    prev.has_build = b != NULL;
    if (b) prev.build = *b;
  }
  {
    Shown *t = old_shown; old_shown = cur_shown; cur_shown = t;
    memset(cur_shown->shown, 0, sizeof(cur_shown->shown));
    memset(cur_shown->row_shown, 0, sizeof(cur_shown->row_shown));
    memset(cur_shown->win_shown, 0, sizeof(cur_shown->win_shown));
    memset(cur_shown->drawn, 0, sizeof(cur_shown->drawn));
    memset(cur_shown->art_changed, 0, sizeof(cur_shown->art_changed));
    cur_shown->regs_changed = 0;
    cur_shown->valid = 0;
  }
  stats.seconds += (double)(clock() - t0) / CLOCKS_PER_SEC;
}

/* ---- public ------------------------------------------------------------------ */

static void rom_write(uint32_t at, const uint8_t *bytes, size_t n)
{
  size_t i;
  for (i = 0; i < n; i++) WRITE_BYTE(cart.rom, at + i, bytes[i]);
}

static int rom_is(uint32_t at, const uint8_t *bytes, size_t n)
{
  size_t i;
  for (i = 0; i < n; i++) if (READ_BYTE(cart.rom, at + i) != bytes[i]) return 0;
  return 1;
}

int interp_start(void)
{
  uint8_t jsr[6] = { 0x4E, 0xB9, 0, 0, 0, 0 };
  size_t i;

  interp_stop();
  if (!rom_is(SITE_OBJ1, obj_site_bytes, 6) || !rom_is(SITE_OBJ2, obj_site_bytes, 6) ||
      !rom_is(SITE_END, end_site_bytes, 6))
    return 0;
  for (i = 0; i < 0x80; i++) if (READ_BYTE(cart.rom, HOOK_CODE + i) != 0xFF) return 0;

  rom_write(HOOK_OBJ, hook_obj, sizeof(hook_obj));
  rom_write(HOOK_END, hook_end, sizeof(hook_end));
  jsr[2] = (uint8_t)(HOOK_OBJ >> 24); jsr[3] = (uint8_t)(HOOK_OBJ >> 16); jsr[4] = (uint8_t)(HOOK_OBJ >> 8); jsr[5] = (uint8_t)HOOK_OBJ;
  rom_write(SITE_OBJ1, jsr, 6);
  rom_write(SITE_OBJ2, jsr, 6);
  jsr[2] = (uint8_t)(HOOK_END >> 24); jsr[3] = (uint8_t)(HOOK_END >> 16); jsr[4] = (uint8_t)(HOOK_END >> 8); jsr[5] = (uint8_t)HOOK_END;
  rom_write(SITE_END, jsr, 6);

  /* jsr + the log moves + rts; the replaced instruction runs in the hook */
  refund_obj = m68k_op_cycles(0x4EB9) + m68k_op_cycles(0x33D0) + m68k_op_cycles(0x33C0) +
               m68k_op_cycles(0x33C1) + m68k_op_cycles(0x33CE) + m68k_op_cycles(0x33C8) + m68k_op_cycles(0x4E75);
  refund_end = m68k_op_cycles(0x4EB9) + m68k_op_cycles(0x33CE) + m68k_op_cycles(0x4E75);
  m68k.memory_map[LOG_BANK].write16 = log_w16;
  active = 1;
  interp_reset();
  hf_line_hook = on_line;
  hf_frame_hook = on_frame;
  return 1;
}

void interp_stop(void)
{
  hf_line_hook = NULL;
  hf_frame_hook = NULL;
  active = 0;
  mid_ok = 0;
}

void interp_reset(void)
{
  prev.valid = 0;
  shown_a.valid = shown_b.valid = 0;
  memset(shown_a.win_shown, 0, sizeof(shown_a.win_shown)); memset(shown_b.win_shown, 0, sizeof(shown_b.win_shown));
  memset(shown_a.row_shown, 0, sizeof(shown_a.row_shown)); memset(shown_b.row_shown, 0, sizeof(shown_b.row_shown));
  memset(shown_a.shown, 0, sizeof(shown_a.shown)); memset(shown_a.drawn, 0, sizeof(shown_a.drawn));
  memset(shown_b.shown, 0, sizeof(shown_b.shown)); memset(shown_b.drawn, 0, sizeof(shown_b.drawn));
  prev.has_build = 0;
  prev.dx = prev.dy = 0;
  building = 0;
  memset(builds, 0, sizeof(builds));
  mid_ok = 0;
  memset(&stats, 0, sizeof(stats));
  if (active) m68k.memory_map[LOG_BANK].write16 = log_w16;
}

const uint32_t *interp_frame(int *width, int *height, int *pitch_bytes)
{
  if (!active || !mid_ok) return NULL;
  *width  = bitmap.viewport.w + 2 * bitmap.viewport.x;
  *height = bitmap.viewport.h + 2 * bitmap.viewport.y + config.v_extra_lines + config.v_extra_below;
  *pitch_bytes = bitmap.pitch;
  return midbuf;
}

void interp_stats(InterpStats *out) { *out = stats; }
