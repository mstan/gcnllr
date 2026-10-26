/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_SOFTWARE_GX_PLATFORM_H
#define GCNLLR_SOFTWARE_GX_PLATFORM_H
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#define _mkdir(path) mkdir(path,0700)
#endif
#endif
