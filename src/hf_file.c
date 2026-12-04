#include "hf_file.h"

#ifdef _WIN32
#include <windows.h>

FILE *hf_fopen(const char *utf8_path, const char *mode)
{
  wchar_t wpath[1024], wmode[16];
  if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return NULL;
  if (!MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 16)) return NULL;
  return _wfopen(wpath, wmode);
}
#elif defined(__ANDROID__)
#include <SDL.h>

/* The launcher art is inside the APK, where fopen can't see it. SDL's file
   reader can (a relative path is an APK asset), so a relative path that
   fopen can't open is read through SDL, behind a normal FILE. */
static int rw_read(void *cookie, char *buf, int n)
{
  return (int)SDL_RWread((SDL_RWops *)cookie, buf, 1, (size_t)n);
}

static fpos_t rw_seek(void *cookie, fpos_t offset, int whence)
{
  int w = whence == SEEK_CUR ? RW_SEEK_CUR : whence == SEEK_END ? RW_SEEK_END : RW_SEEK_SET;
  return (fpos_t)SDL_RWseek((SDL_RWops *)cookie, (Sint64)offset, w);
}

static int rw_close(void *cookie)
{
  return SDL_RWclose((SDL_RWops *)cookie);
}

FILE *hf_fopen(const char *utf8_path, const char *mode)
{
  FILE *f = fopen(utf8_path, mode);
  SDL_RWops *rw;
  if (f || utf8_path[0] == '/' || mode[0] != 'r') return f;
  rw = SDL_RWFromFile(utf8_path, "rb");
  if (!rw) return NULL;
  f = funopen(rw, rw_read, NULL, rw_seek, rw_close);
  if (!f) SDL_RWclose(rw);
  return f;
}
#else
FILE *hf_fopen(const char *utf8_path, const char *mode)
{
  return fopen(utf8_path, mode);
}
#endif
