#ifndef SC64_DEBUG_H
#define SC64_DEBUG_H

#include "config.h"

/* Declared unconditionally. When PRACTICE_ENABLE_DEBUG is 0 these resolve to
   empty functions in sc64_debug.c (NOT macros — IDO's C89 cfe rejects variadic
   macros like `#define f(a, ...)`), and none of the debug buffers/stacks are
   compiled in, so the feature still costs no BSS when off. */
void sc64_debug_init(void);
void sc64_debug_print(const char *fmt, ...);
/* Manually log a full game/thread/RCP snapshot (no crash needed). */
void sc64_debug_snapshot(const char *tag);

#endif /* SC64_DEBUG_H */
