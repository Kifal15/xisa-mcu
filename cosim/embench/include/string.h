/* ISA-neutral C library declarations: used by every build, so that no build picks
 * up macros or tables of one particular C library. */
#ifndef EMB_STRING_H
#define EMB_STRING_H
#include <stddef.h>
void *memcpy(void *, const void *, size_t); void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t); int memcmp(const void *, const void *, size_t); size_t strlen(const char *); char *strchr(const char *, int);
#endif
