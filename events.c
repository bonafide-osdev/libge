//              ---- events.c ----
// this source code (making up part of the library for windows)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

// What's happened to our windows, and what keys type

#include "stdlib.h"
#include "string.h"
#include "con/keys.h"

#include "libge.h"

struct kept {
	struct kept *next;
	ge_event event;
};

static struct kept *first = NULL, *last = NULL;

// What a US keyboard types for these
static char character_of(u8 key, u32 modifiers){
	static const char digits[] = "1234567890", shifted[] = "!@#$%^&*()";
	static const char others[] = "\n\033\b\t -=[]\\\\;'`,./"; // (from KEY_ENTER)
	static const char others_shifted[] = "\n\033\b\t _+{}||:\"~<>?";
	static const char pad[] = "/*-+\n"; // (from KEYPAD_SLASH)
	static const char pad_digits[] = "1234567890.";
	const bool shift = modifiers & SESSION_MODIFIER_SHIFT;
	if(modifiers & (SESSION_MODIFIER_CTRL | SESSION_MODIFIER_ALT | SESSION_MODIFIER_SUPER)){
		return 0; // (that's for the program to do something with)
	}else if(key >= KEY_A && key < KEY_A + 26){
		return (shift != ((modifiers & SESSION_MODIFIER_CAPS_LOCK) != 0) ? 'A' : 'a') + key - KEY_A;
	}else if(key >= KEY_1 && key < KEY_1 + 10){
		return (shift ? shifted : digits)[key - KEY_1];
	}else if(key >= KEY_ENTER && key < KEY_ENTER + sizeof(others) - 1){
		return (shift ? others_shifted : others)[key - KEY_ENTER];
	}else if(key >= KEYPAD_SLASH && key < KEYPAD_SLASH + sizeof(pad) - 1){
		return pad[key - KEYPAD_SLASH];
	}else if(key >= KEYPAD_1 && key < KEYPAD_1 + sizeof(pad_digits) - 1 && (modifiers & SESSION_MODIFIER_NUM_LOCK)){
		return pad_digits[key - KEYPAD_1];
	}
	return 0;
}

void __ge_happened(const session_event *e){
	static const u8 types[] = {
		[SESSION_EVENT_KEY] = GE_KEY, [SESSION_EVENT_MOVE] = GE_MOVE, [SESSION_EVENT_GONE] = GE_GONE,
		[SESSION_EVENT_BUTTON] = GE_BUTTON, [SESSION_EVENT_WHEEL] = GE_WHEEL, [SESSION_EVENT_SIZE] = GE_SIZE,
		[SESSION_EVENT_CLOSE] = GE_CLOSE, [SESSION_EVENT_KEYBOARD] = GE_KEYBOARD,
	};
	ge_window *w = __ge_find(e->window);
	if(w == NULL || e->what == 0 || e->what >= sizeof(types)){
		return; // (we've just closed it, or it's something newer than us)
	}
	const ge_event event = {
		.type = types[e->what],
		.window = w,
		.key = (e->what == SESSION_EVENT_KEY) ? e->number : 0,
		.again = e->what == SESSION_EVENT_KEY && e->pressed == SESSION_KEY_AGAIN,
		.character = (e->what == SESSION_EVENT_KEY && e->pressed) ? character_of(e->number, e->modifiers) : 0,
		.button = (e->what == SESSION_EVENT_BUTTON) ? e->number : 0,
		.pressed = e->pressed != 0,
		.x = e->x,
		.y = e->y,
		.modifiers = e->modifiers,
	};
	// (only where it is now, and the last size, matter)
	if(last != NULL && last->event.type == event.type && last->event.window == w && (event.type == GE_MOVE || event.type == GE_SIZE)){
		last->event = event;
		return;
	}
	struct kept *k = malloc(sizeof(*k));
	if(k != NULL){
		*k = (struct kept){ NULL, event };
		if(last != NULL){
			last->next = k;
		}else{
			first = k;
		}
		last = k;
	}
}

void __ge_forget(const ge_window *w){
	struct kept **at = &first;
	last = NULL;
	while(*at != NULL){
		struct kept *k = *at;
		if(k->event.window == w){
			*at = k->next;
			free(k);
		}else{
			last = k;
			at = &k->next;
		}
	}
}

bool ge_wait(ge_event *event){
	while(first == NULL){
		bool other = false;
		if(!__ge_receive(&other)){
			return false;
		}
		if(other){
			*event = (ge_event){ .type = GE_OTHER };
			return true;
		}
	}
	struct kept *k = first;
	*event = k->event;
	first = k->next;
	last = (first == NULL) ? NULL : last;
	free(k);
	return true;
}
