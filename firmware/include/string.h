/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1 on the FM-1: the core's <string.h> (libc.c and acid1_fm1.c define these) */
#ifndef ACID1_FM1_STRING_H
#define ACID1_FM1_STRING_H
void *memset(void *d, int c, unsigned n);
void *memcpy(void *d, const void *s, unsigned n);
void *memmove(void *d, const void *s, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);
#endif
