//              ---- libge.h ----
// this source code (making up part of the library for windows)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

#ifndef libge_h
#define libge_h

#include "graphics/ge.h"

// Wait for anything from the session. false: it's gone
bool __ge_receive(void);

// Something happened. (It's kept until ge_wait)
void __ge_happened(const session_event *e);
// This window's gone, so nothing about it matters
void __ge_forget(const ge_window *w);

ge_window *__ge_find(u32 number);

#endif
