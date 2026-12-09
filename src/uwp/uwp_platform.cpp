/*
 * uwp_platform.cpp - ROM file picker for the Xbox / UWP build (experimental).
 *
 * UWP apps can't open files anywhere on the disk, so the picked ROM is
 * copied into the app's LocalState folder, where plain C file calls work.
 * C++/CX (/ZW) only because the picker is a Windows Runtime API; the rest
 * of the game stays C.
 */
#include <windows.h>
#include <ppltasks.h>
#include <atomic>
#include "uwp_platform.h"

using namespace Windows::Storage;
using namespace Windows::Storage::Pickers;
using namespace concurrency;

enum { PICK_IDLE, PICK_BUSY, PICK_DONE, PICK_FAILED };
static std::atomic<int> pick_state(PICK_IDLE);
static char picked_path[1024];

static void to_utf8(Platform::String ^s, char *out, size_t n)
{
  if (!n) return;
  out[0] = 0;
  if (!WideCharToMultiByte(CP_UTF8, 0, s->Data(), -1, out, (int)n, NULL, NULL)) out[0] = 0;
}

extern "C" void uwp_local_rom_path(char *out, size_t n)
{
  to_utf8(ApplicationData::Current->LocalFolder->Path + "\\rom.gen", out, n);
}

extern "C" void uwp_pick_rom_start(void)
{
  int idle = PICK_IDLE;
  if (!pick_state.compare_exchange_strong(idle, PICK_BUSY)) return;
  try
  {
    FileOpenPicker ^picker = ref new FileOpenPicker();
    picker->ViewMode = PickerViewMode::List;
    picker->SuggestedStartLocation = PickerLocationId::ComputerFolder;
    picker->FileTypeFilter->Append(".gen");
    picker->FileTypeFilter->Append(".bin");
    picker->FileTypeFilter->Append(".md");
    picker->FileTypeFilter->Append(".smd");

    /* Both steps continue on this (the UI) thread, when SDL pumps events. */
    create_task(picker->PickSingleFileAsync()).then([](StorageFile ^file) -> task<StorageFile ^>
    {
      if (!file) return task_from_result<StorageFile ^>(nullptr);
      return create_task(file->CopyAsync(ApplicationData::Current->LocalFolder, "rom.gen",
                                         NameCollisionOption::ReplaceExisting));
    }).then([](task<StorageFile ^> t)
    {
      try
      {
        StorageFile ^copy = t.get();
        if (!copy) { pick_state = PICK_IDLE; return; }   /* cancelled */
        to_utf8(copy->Path, picked_path, sizeof(picked_path));
        pick_state = picked_path[0] ? PICK_DONE : PICK_FAILED;
      }
      catch (Platform::Exception ^)
      {
        pick_state = PICK_FAILED;
      }
    });
  }
  catch (Platform::Exception ^)
  {
    pick_state = PICK_FAILED;
  }
}

extern "C" int uwp_pick_rom_poll(char *out, size_t n)
{
  int s = pick_state;
  if (s == PICK_DONE)
  {
    strncpy_s(out, n, picked_path, _TRUNCATE);
    pick_state = PICK_IDLE;
    return 1;
  }
  if (s == PICK_FAILED)
  {
    pick_state = PICK_IDLE;
    return -1;
  }
  return 0;
}
