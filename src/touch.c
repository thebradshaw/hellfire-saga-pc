/*
 * touch.c - on-screen controls for touch screens. See touch.h.
 *
 * Sizes are fractions of the screen height, so the controls are the same
 * physical size in any orientation of a wide phone. Each finger is tied to
 * the control it first touched: the D-pad finger can slide all around the
 * pad, and the button finger can slide from A to B to C.
 */
#include <math.h>
#include "touch.h"
#include "emu.h"

#define MAX_FINGERS 10

enum { CTL_NONE, CTL_DPAD, CTL_BUTTONS, CTL_START, CTL_PAUSE };

typedef struct { float x, y, r; } Circle;
typedef struct { float x, y, w, h; } Box;

typedef struct
{
  Circle dpad;
  Circle btn[3];        /* A, B, C */
  Box    start, pause;
} Layout;

typedef struct
{
  int           used;
  SDL_FingerID  id;
  int           ctl;
  float         x, y;   /* screen pixels */
} Finger;

static Finger fingers[MAX_FINGERS];
static int    shown, playing;
static int    screen_w = 1, screen_h = 1;   /* renderer output, last draw */

static Layout layout(int w, int h)
{
  Layout l;
  float u = (float)h, m = u * 0.05f, b = u * 0.085f;
  l.dpad.r = u * 0.19f;
  l.dpad.x = m + l.dpad.r * 1.15f;
  l.dpad.y = h - m - l.dpad.r * 1.15f;
  /* A, B, C rise from left to right, like the Genesis pad. */
  l.btn[2].x = w - m - b * 1.2f;        l.btn[2].y = h - m - b * 3.6f;
  l.btn[1].x = l.btn[2].x - b * 2.35f;  l.btn[1].y = l.btn[2].y + b * 1.0f;
  l.btn[0].x = l.btn[1].x - b * 2.35f;  l.btn[0].y = l.btn[1].y + b * 1.0f;
  l.btn[0].r = l.btn[1].r = l.btn[2].r = b;
  l.start.w = u * 0.2f;  l.start.h = u * 0.08f;
  l.start.x = w - m - l.start.w;  l.start.y = m;
  l.pause.w = u * 0.1f;  l.pause.h = u * 0.08f;
  l.pause.x = m;  l.pause.y = m;
  return l;
}

static float dist2(float ax, float ay, float bx, float by)
{
  return (ax - bx) * (ax - bx) + (ay - by) * (ay - by);
}

static int in_box(const Box *b, float x, float y, float grow)
{
  return x >= b->x - grow && x < b->x + b->w + grow && y >= b->y - grow && y < b->y + b->h + grow;
}

/* The A/B/C button under (x, y), or -1. Generous, so a thumb can't miss. */
static int button_at(const Layout *l, float x, float y)
{
  int i, best = -1;
  float best_d = 0;
  for (i = 0; i < 3; i++)
  {
    float d = dist2(x, y, l->btn[i].x, l->btn[i].y);
    float reach = l->btn[i].r * 1.5f;
    if (d < reach * reach && (best < 0 || d < best_d)) { best = i; best_d = d; }
  }
  return best;
}

static int control_at(const Layout *l, float x, float y)
{
  float reach = l->dpad.r * 1.6f;
  if (in_box(&l->pause, x, y, l->pause.h * 0.5f)) return CTL_PAUSE;
  if (in_box(&l->start, x, y, l->start.h * 0.5f)) return CTL_START;
  if (dist2(x, y, l->dpad.x, l->dpad.y) < reach * reach) return CTL_DPAD;
  if (button_at(l, x, y) >= 0) return CTL_BUTTONS;
  return CTL_NONE;
}

/* D-pad directions from a finger: eight ways, with a small dead centre. */
static uint16_t dpad_bits(const Layout *l, float x, float y)
{
  float dx = x - l->dpad.x, dy = y - l->dpad.y;
  float d = sqrtf(dx * dx + dy * dy);
  uint16_t b = 0;
  if (d < l->dpad.r * 0.2f) return 0;
  /* within 22.5 degrees of an axis: that direction only */
  if (dx < -0.38f * d) b |= EMU_BTN_LEFT;
  if (dx >  0.38f * d) b |= EMU_BTN_RIGHT;
  if (dy < -0.38f * d) b |= EMU_BTN_UP;
  if (dy >  0.38f * d) b |= EMU_BTN_DOWN;
  return b;
}

void touch_init(int show_at_start)
{
  SDL_memset(fingers, 0, sizeof(fingers));
  shown = show_at_start;
}

void touch_set_playing(int p)
{
  if (!p && playing) SDL_memset(fingers, 0, sizeof(fingers));
  playing = p;
}

static Finger *find(SDL_FingerID id)
{
  int i;
  for (i = 0; i < MAX_FINGERS; i++)
    if (fingers[i].used && fingers[i].id == id) return &fingers[i];
  return NULL;
}

MenuAction touch_event(const SDL_Event *e)
{
  switch (e->type)
  {
    case SDL_FINGERDOWN:
    {
      Layout l = layout(screen_w, screen_h);
      float x = e->tfinger.x * screen_w, y = e->tfinger.y * screen_h;
      int i, ctl;
      shown = 1;
      if (!playing) break;
      ctl = control_at(&l, x, y);
      if (ctl == CTL_PAUSE) return MENU_PAUSE;
      if (ctl == CTL_NONE) break;
      for (i = 0; i < MAX_FINGERS; i++)
        if (!fingers[i].used)
        {
          fingers[i].used = 1;
          fingers[i].id = e->tfinger.fingerId;
          fingers[i].ctl = ctl;
          fingers[i].x = x;
          fingers[i].y = y;
          break;
        }
      break;
    }

    case SDL_FINGERMOTION:
    {
      Finger *f = find(e->tfinger.fingerId);
      if (f) { f->x = e->tfinger.x * screen_w; f->y = e->tfinger.y * screen_h; }
      break;
    }

    case SDL_FINGERUP:
    {
      Finger *f = find(e->tfinger.fingerId);
      if (f) f->used = 0;
      break;
    }

    /* A controller or keyboard in use: get the controls out of the way. */
    case SDL_CONTROLLERBUTTONDOWN:
      shown = 0;
      break;
    case SDL_KEYDOWN:
      if (e->key.keysym.sym != SDLK_AC_BACK) shown = 0;
      break;

    default:
      break;
  }
  return MENU_NONE;
}

uint16_t touch_pad(void)
{
  Layout l = layout(screen_w, screen_h);
  uint16_t b = 0;
  int i;
  static const uint16_t abc[3] = { EMU_BTN_A, EMU_BTN_B, EMU_BTN_C };
  if (!playing) return 0;
  for (i = 0; i < MAX_FINGERS; i++)
  {
    const Finger *f = &fingers[i];
    if (!f->used) continue;
    if (f->ctl == CTL_DPAD) b |= dpad_bits(&l, f->x, f->y);
    else if (f->ctl == CTL_START) b |= EMU_BTN_START;
    else if (f->ctl == CTL_BUTTONS)
    {
      int k = button_at(&l, f->x, f->y);
      if (k >= 0) b |= abc[k];
    }
  }
  return b;
}

/* ---- drawing ---------------------------------------------------------------- */

static void fill_circle(SDL_Renderer *r, float cx, float cy, float rad, SDL_Color c)
{
  enum { N = 40 };
  SDL_Vertex v[N + 1];
  int idx[N * 3], i;
  v[0].position.x = cx; v[0].position.y = cy; v[0].color = c;
  v[0].tex_coord.x = v[0].tex_coord.y = 0;
  for (i = 0; i < N; i++)
  {
    float a = (float)i * 6.2831853f / N;
    v[i + 1].position.x = cx + cosf(a) * rad;
    v[i + 1].position.y = cy + sinf(a) * rad;
    v[i + 1].color = c;
    v[i + 1].tex_coord.x = v[i + 1].tex_coord.y = 0;
    idx[i * 3] = 0;
    idx[i * 3 + 1] = i + 1;
    idx[i * 3 + 2] = (i + 1) % N + 1;
  }
  SDL_RenderGeometry(r, NULL, v, N + 1, idx, N * 3);
}

static void fill_rect(SDL_Renderer *r, float x, float y, float w, float h, SDL_Color c)
{
  SDL_FRect rc;
  rc.x = x; rc.y = y; rc.w = w; rc.h = h;
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
  SDL_RenderFillRectF(r, &rc);
}

/* 5x7 letters for the button labels. */
static const unsigned char *glyph(char ch)
{
  static const unsigned char A[7] = { 14, 17, 17, 31, 17, 17, 17 };
  static const unsigned char B[7] = { 30, 17, 17, 30, 17, 17, 30 };
  static const unsigned char C[7] = { 14, 17, 16, 16, 16, 17, 14 };
  static const unsigned char S[7] = { 15, 16, 16, 14, 1, 1, 30 };
  static const unsigned char T[7] = { 31, 4, 4, 4, 4, 4, 4 };
  static const unsigned char R[7] = { 30, 17, 17, 30, 20, 18, 17 };
  switch (ch)
  {
    case 'A': return A; case 'B': return B; case 'C': return C;
    case 'S': return S; case 'T': return T; case 'R': return R;
    default:  return NULL;
  }
}

static void label(SDL_Renderer *r, float cx, float cy, const char *s, float px, SDL_Color c)
{
  int n = (int)SDL_strlen(s), i, row, col;
  float x = cx - (n * 6 - 1) * px / 2, y = cy - 3.5f * px;
  for (i = 0; i < n; i++, x += 6 * px)
  {
    const unsigned char *g = glyph(s[i]);
    if (!g) continue;
    for (row = 0; row < 7; row++)
      for (col = 0; col < 5; col++)
        if (g[row] & (16 >> col)) fill_rect(r, x + col * px, y + row * px, px, px, c);
  }
}

void touch_draw(SDL_Renderer *r, int out_w, int out_h)
{
  Layout l;
  uint16_t held;
  int i;
  const SDL_Color base = { 255, 255, 255, 46 }, lit = { 255, 255, 255, 120 };
  const SDL_Color ink = { 255, 255, 255, 150 }, arms = { 255, 255, 255, 50 };
  static const uint16_t abc[3] = { EMU_BTN_A, EMU_BTN_B, EMU_BTN_C };

  if (out_w > 0 && out_h > 0) { screen_w = out_w; screen_h = out_h; }
  if (!playing || !shown) return;
  l = layout(screen_w, screen_h);
  held = touch_pad();
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

  /* D-pad: a disc with a cross; held directions light up. */
  {
    float cx = l.dpad.x, cy = l.dpad.y, R = l.dpad.r, arm = R * 0.36f;
    fill_circle(r, cx, cy, R, base);
    fill_rect(r, cx - arm / 2, cy - R * 0.85f, arm, R * 1.7f, arms);
    fill_rect(r, cx - R * 0.85f, cy - arm / 2, R * 1.7f, arm, arms);
    if (held & EMU_BTN_UP)    fill_rect(r, cx - arm / 2, cy - R * 0.85f, arm, R * 0.85f - arm / 2, lit);
    if (held & EMU_BTN_DOWN)  fill_rect(r, cx - arm / 2, cy + arm / 2, arm, R * 0.85f - arm / 2, lit);
    if (held & EMU_BTN_LEFT)  fill_rect(r, cx - R * 0.85f, cy - arm / 2, R * 0.85f - arm / 2, arm, lit);
    if (held & EMU_BTN_RIGHT) fill_rect(r, cx + arm / 2, cy - arm / 2, R * 0.85f - arm / 2, arm, lit);
  }

  for (i = 0; i < 3; i++)
  {
    const Circle *c = &l.btn[i];
    fill_circle(r, c->x, c->y, c->r, (held & abc[i]) ? lit : base);
    label(r, c->x, c->y, i == 0 ? "A" : i == 1 ? "B" : "C", c->r * 0.13f, ink);
  }

  fill_rect(r, l.start.x, l.start.y, l.start.w, l.start.h, (held & EMU_BTN_START) ? lit : base);
  label(r, l.start.x + l.start.w / 2, l.start.y + l.start.h / 2, "START", l.start.h * 0.09f, ink);

  /* Pause: two bars. */
  fill_rect(r, l.pause.x, l.pause.y, l.pause.w, l.pause.h, base);
  {
    float bw = l.pause.w * 0.14f, bh = l.pause.h * 0.56f, y = l.pause.y + (l.pause.h - bh) / 2;
    fill_rect(r, l.pause.x + l.pause.w * 0.32f, y, bw, bh, ink);
    fill_rect(r, l.pause.x + l.pause.w * 0.54f, y, bw, bh, ink);
  }
}
