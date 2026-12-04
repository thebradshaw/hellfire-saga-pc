/*
 * android.c - Android-only glue: the ROM file picker. See android.h.
 */
#include <stdio.h>
#include <string.h>
#include <jni.h>
#include <SDL.h>
#include "android.h"
#include "settings.h"

void android_pick_rom(void)
{
  JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
  jobject activity = (jobject)SDL_AndroidGetActivity();
  jclass cls;
  jmethodID pick;
  if (!env || !activity) return;
  cls = (*env)->GetObjectClass(env, activity);
  pick = (*env)->GetMethodID(env, cls, "pickRom", "()V");
  if (pick) (*env)->CallVoidMethod(env, activity, pick);
  if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
  (*env)->DeleteLocalRef(env, cls);
  (*env)->DeleteLocalRef(env, activity);
}

int android_keep_rom(const char *picked, char *out, size_t n)
{
  char path[1100];
  snprintf(path, sizeof(path), "%shellfire.gen", settings_dir());
  if (strcmp(picked, path) != 0 && rename(picked, path) != 0) return 0;
  snprintf(out, n, "%s", path);
  return 1;
}

void android_drop_rom(const char *picked)
{
  char kept[1100];
  snprintf(kept, sizeof(kept), "%shellfire.gen", settings_dir());
  if (strcmp(picked, kept) != 0) remove(picked);
}
