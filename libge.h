//              ---- libge.h ----
// this source code (making up part of the library for windows)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

#ifndef libge_h
#define libge_h

#include "graphics/ge.h"

// Wait for the next message, and do what it says. other: it can be from any cap, if ge_others wants those, and this is set if it
// was (NULL: only the session's). false: that has gone
bool __ge_receive(bool *other);

// Something happened. (It's kept until ge_wait)
void __ge_happened(const session_event *e);
// This window's gone, so nothing about it matters
void __ge_forget(const ge_window *w);

ge_window *__ge_find(u32 number);

#endif
