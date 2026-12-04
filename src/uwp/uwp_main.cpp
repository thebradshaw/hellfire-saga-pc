/*
 * uwp_main.cpp - the Windows Runtime entry point for the Xbox / UWP build.
 * SDL starts the app's window and then calls our C main (renamed SDL_main
 * by SDL_main.h). The same as SDL's own SDL_winrt_main_NonXAML.cpp.
 */
#include "SDL_main.h"
#include <wrl.h>

#ifdef _MSC_VER
#pragma warning(disable : 4447)
#pragma comment(lib, "runtimeobject.lib")
#endif

int CALLBACK WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
  return SDL_WinRTRunApp(SDL_main, NULL);
}
