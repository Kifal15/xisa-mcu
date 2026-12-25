#ifndef EMB_ASSERT_H
#define EMB_ASSERT_H
#define assert(e) ((e) ? (void)0 : __builtin_trap())
#endif
