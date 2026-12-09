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
#include <unistd.h>
#include <SDL.h>

/* The launcher art is inside the APK, where fopen can't see it. SDL can (a
   relative path is an APK asset), so a relative path that fopen can't open
   is read through SDL into a scratch file in the app's folder, which is
   unlinked at once and handed back open. The files are small. */
FILE *hf_fopen(const char *utf8_path, const char *mode)
{
  FILE *f = fopen(utf8_path, mode);
  char tmp[1100];
  const char *dir;
  void *data;
  size_t size = 0;
  if (f || utf8_path[0] == '/' || mode[0] != 'r') return f;
  data = SDL_LoadFile(utf8_path, &size);
  dir = SDL_AndroidGetInternalStoragePath();
  if (!data || !dir) { SDL_free(data); return NULL; }
  snprintf(tmp, sizeof(tmp), "%s/.asset_%d", dir, (int)getpid());
  f = fopen(tmp, "w+b");
  if (f)
  {
    unlink(tmp);
    if (fwrite(data, 1, size, f) != size) { fclose(f); f = NULL; }
    else rewind(f);
  }
  SDL_free(data);
  return f;
}
#else
FILE *hf_fopen(const char *utf8_path, const char *mode)
{
  return fopen(utf8_path, mode);
}
#endif
