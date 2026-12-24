// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef HOST_3DS_H
#define HOST_3DS_H
#include <stdarg.h>
#include <stdbool.h>
void Host3ds_LogV(const char* fmt, va_list ap);
void Host3ds_Fatal(const char* text) __attribute__((noreturn));
void Port_PpuParallel(void (*func)(void*, int), void* arg, int lines);
bool Port_PpuSkipFrame(void);
#endif
