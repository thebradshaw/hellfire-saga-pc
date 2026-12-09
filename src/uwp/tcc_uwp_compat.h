/*
 * tcc_uwp_compat.h - lets the bundled TinyCC run inside a UWP app
 * (Xbox build, experimental). Force-included into libtcc only; TinyCC's
 * own files stay unchanged.
 *
 * UWP apps may only make memory executable through the *FromApp calls, and
 * only with the codeGeneration capability (see uwp/Package.appxmanifest).
 * TinyCC writes code into read-write pages and then turns them read-execute,
 * which is exactly what those calls allow. We never load DLLs.
 */
#ifndef HF_TCC_UWP_COMPAT_H
#define HF_TCC_UWP_COMPAT_H

#define WIN32_LEAN_AND_MEAN 1
#include <windows.h>

#define VirtualAlloc(addr, size, type, prot) VirtualAllocFromApp((addr), (size), (type), (prot))
#define VirtualProtect(addr, size, prot, old) VirtualProtectFromApp((addr), (size), (prot), (old))

static __inline HMODULE hf_tcc_no_dll(const char *name) { (void)name; return NULL; }
#define LoadLibraryA(name) hf_tcc_no_dll(name)

#endif
