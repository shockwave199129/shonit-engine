// Lets a program that is built on a new Linux run on older ones as well. A new system library offers new versions
// of a few functions, and a program that uses those does not start anywhere else. The old versions do the same here.
// Include it before everything else.
#ifndef SHONIT_OLD_GLIBC_H
#define SHONIT_OLD_GLIBC_H
#if defined(__linux__) && defined(__x86_64__)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <features.h>
#ifdef __GLIBC__
#undef __GLIBC_USE_C2X_STRTOL
#undef __GLIBC_USE_C23_STRTOL
#define __GLIBC_USE_C2X_STRTOL 0
#define __GLIBC_USE_C23_STRTOL 0
__asm__(".symver fmod,fmod@GLIBC_2.2.5");
__asm__(".symver fmodf,fmodf@GLIBC_2.2.5");
#endif
#endif
#endif
