//              ---- ge.c ----
// this source code (making up part of the library for windows)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

// Our windows, and the session that has a copy of them

#include "stdlib.h"
#include "string.h"
#include "unistd.h"
#include "sys/os.h"
#include "auth/auth.h"
#include "loader/start.h"

#include "libge.h"

#define TRIES 200 // (each is TRY_TIME later)
#define TRY_TIME 25000 // (microseconds)
#define MESSAGE_MOST 16384 // (no more than this can wait for us)
#define WORTH_SHARING (4 * SESSION_PIXELS) // fewer pixels than this are quick enough in packets
#define SAME_ROWS 4 // fewer rows than this that are all one colour aren't worth a packet

static cap_id session = { CAP_ALL };
static int waiting = 0; // how many packets it hasn't taken yet
static u32 screen_width, screen_height;
static ge_window *windows = NULL;
static bool asked = false; // to share memory
static cap_id shared_cap;
static u8 *shared = NULL; // (NULL: we don't)
static u32 slot = 0; // which is next
static u32 next_number = 1;

// ---- Talking to it ----
static void lost(void){
	if(session.id != CAP_ALL){
		cap_destroy(session);
		session.id = CAP_ALL;
	}
	if(shared != NULL){
		cap_destroy(shared_cap);
		shared = NULL;
	}
	asked = false;
}

union packet {
	graphics_packet header;
	session_event event;
	session_text text;
	graphics_shared shared;
	u8 room[sizeof(session_text) + SESSION_TEXT];
};
static union packet *pasted = NULL; // where the answer to SESSION_PASTE goes (NULL: we didn't ask)
static bool pasted_ok;
static void (*others)(cap_id from, const void *message, size_t size) = NULL;
static void *message = NULL; // (for those)

bool ge_others(void (*other)(cap_id from, const void *message, size_t size)){
	if(message == NULL && (message = malloc(MESSAGE_MOST)) == NULL){
		return false;
	}
	others = other;
	return true;
}

bool __ge_receive(bool *other){
	static union packet ours;
	union packet *p = &ours;
	const bool all = other != NULL && others != NULL;
	cap_id from = all ? (cap_id){ CAP_ALL } : session;
	if(session.id == CAP_ALL){
		return false;
	}
	if(all){
		p = message;
	}
	const size_t size = ipc_recv(&from, p, all ? MESSAGE_MOST : sizeof(ours), NULL, 0, true);
	if(all && from.id != session.id){
		if(from.id == CAP_ALL){
			yield(); // (NPM's doesn't wait)
		}else{
			others(from, p, size);
			*other = true;
		}
		return true;
	}
	if(size == 0){
		lost();
		return false;
	}
	if(size == sizeof(p->header) && p->header.type == GRAPHICS_TAKEN){
		waiting--;
	}else if(size == sizeof(p->event) && p->header.type == SESSION_EVENT){
		graphics_packet taken = { GRAPHICS_TAKEN, 0 };
		__ge_happened(&p->event);
		if(!ipc_reply(session, &taken, sizeof(taken), NULL, 0)){
			lost();
			return false;
		}
	}
	if(size == sizeof(p->shared) && p->header.type == GRAPHICS_SHARED && shared == NULL){
		shared = graphics_shared_memory(&p->shared);
		shared_cap = p->shared.cap;
	}
	if(pasted != NULL && size >= sizeof(p->text) && p->header.type == SESSION_PASTED && size <= sizeof(ours)){
		memcpy(pasted, p, size);
		pasted_ok = true;
	}
	return true;
}

// Wait until we can send it another packet
static bool wait_for_room(void){
	while(waiting >= SESSION_WAITING){
		if(!__ge_receive(NULL)){
			return false;
		}
	}
	return session.id != CAP_ALL;
}

// Send it a packet, once there's room for it. (The header's filled in here)
static void say(u32 type, void *packet, size_t size){
	graphics_packet *header = packet;
	header->type = type;
	header->data_length = size - sizeof(*header);
	if(!wait_for_room()){
		return;
	}
	if(session.id != CAP_ALL){
		if(ipc_reply(session, packet, size, NULL, 0)){
			waiting++;
		}else{
			lost();
		}
	}
}

cap_id ge_find_session(void){
	bool started = false;
	for(int i = 0; i < TRIES; i++){
		const cap_id cap = auth_get_service(SESSION_SERVICE);
		if(cap.id != CAP_ALL){
			return cap;
		}
		// (another program could start one at the same time: only the first can be the service, so we both find that)
		if(!started && !program_start("session", 0)){
			break;
		}
		started = true;
		usleep(TRY_TIME);
	}
	return (cap_id){ CAP_ALL };
}

bool ge_open(void){
	for(int i = 0; i < 3 && session.id == CAP_ALL; i++){
		session_hello hello = { { SESSION_HELLO, sizeof(hello) - sizeof(hello.header) }, SESSION_VERSION, 0, 0 };
		const cap_id cap = ge_find_session();
		if(cap.id == CAP_ALL){
			return false;
		}
		cap_id from = cap;
		if(ipc_reply(cap, &hello, sizeof(hello), NULL, 0) && ipc_recv(&from, &hello, sizeof(hello), NULL, 0, true) == sizeof(hello)){
			if(hello.version == 0){
				cap_destroy(cap);
				return false;
			}
			session = cap;
			waiting = 0;
			screen_width = hello.width;
			screen_height = hello.height;
		}else{
			cap_destroy(cap); // (its last program ended just then, so it did too)
		}
	}
	return session.id != CAP_ALL;
}

void ge_screen(u32 *width, u32 *height){
	*width = screen_width;
	*height = screen_height;
}

// ---- Windows ----
static bool can_be(u32 width, u32 height){
	return width > 0 && height > 0 && width <= SESSION_SIZE_MAX && height <= SESSION_SIZE_MAX;
}

static void set_title(char *to, const char *title, size_t size){
	strncpy(to, title, size - 1);
	to[size - 1] = '\0';
}

ge_window *__ge_find(u32 number){
	ge_window *w = windows;
	while(w != NULL && w->number != number){
		w = w->next;
	}
	return w;
}

ge_window *ge_window_new(const char *title, u32 width, u32 height){
	ge_window *w = can_be(width, height) ? calloc(1, sizeof(*w)) : NULL;
	draw_colour *pixels = (w != NULL) ? calloc((size_t)width * height, sizeof(*pixels)) : NULL;
	if(pixels == NULL){
		free(w);
		return NULL;
	}
	w->number = next_number++;
	w->picture = (draw_picture){ pixels, width, height, width };
	w->next = windows;
	windows = w;
	session_window m = { .window = w->number, .width = width, .height = height };
	set_title(m.title, title, sizeof(m.title));
	say(SESSION_WINDOW, &m, sizeof(m));
	return w;
}

static void say_about(u32 type, const ge_window *w){
	session_about m = { .window = w->number };
	say(type, &m, sizeof(m));
}

void ge_window_free(ge_window *w){
	ge_window **at = &windows;
	say_about(SESSION_CLOSE, w);
	while(*at != w){
		at = &(*at)->next;
	}
	*at = w->next;
	__ge_forget(w);
	free(w->picture.pixels);
	free(w);
}

void ge_title(ge_window *w, const char *title){
	session_title m = { .window = w->number };
	set_title(m.title, title, sizeof(m.title));
	say(SESSION_TITLE, &m, sizeof(m));
}

bool ge_size(ge_window *w, u32 width, u32 height){
	draw_colour *pixels = can_be(width, height) ? calloc((size_t)width * height, sizeof(*pixels)) : NULL;
	if(pixels == NULL){
		return false;
	}
	free(w->picture.pixels);
	w->picture = (draw_picture){ pixels, width, height, width };
	session_size m = { .window = w->number, .width = width, .height = height };
	say(SESSION_SIZE, &m, sizeof(m));
	return true;
}

void ge_limits(ge_window *w, u32 least_width, u32 least_height, u32 most_width, u32 most_height){
	session_limits m = {
		.window = w->number, .least_width = least_width, .least_height = least_height, .most_width = most_width, .most_height = most_height,
	};
	say(SESSION_LIMITS, &m, sizeof(m));
}

void ge_full(ge_window *w, bool full){
	session_full m = { .window = w->number, .full = full };
	say(SESSION_FULL, &m, sizeof(m));
}

// ---- What's in them ----
struct part {
	int x, y, width, height;
};

static const draw_colour *row_of(const ge_window *w, const struct part *p, int row){
	return w->picture.pixels + (size_t)(p->y + row) * w->picture.row + p->x;
}

// How many rows from this one are all the same colour ?
static int same_rows(const ge_window *w, const struct part *p, int row){
	const draw_colour colour = *row_of(w, p, row);
	int count = 0;
	for(; row + count < p->height; count++){
		const draw_colour *pixels = row_of(w, p, row + count);
		for(int i = 0; i < p->width; i++){
			if(pixels[i] != colour){
				return count;
			}
		}
	}
	return count;
}

static void say_draw(u32 type, const ge_window *w, struct part p){
	static union {
		session_draw m;
		u8 room[sizeof(session_draw) + SESSION_PIXELS * sizeof(draw_colour)];
	} b;
	const size_t row = (type == SESSION_FILL) ? 1 : p.width, rows = (type == SESSION_FILL) ? 1 : p.height;
	b.m.window = w->number;
	b.m.x = p.x;
	b.m.y = p.y;
	b.m.width = p.width;
	b.m.height = p.height;
	for(size_t i = 0; i < rows; i++){
		memcpy(b.m.pixels + i * row, row_of(w, &p, i), row * sizeof(draw_colour));
	}
	say(type, &b, sizeof(b.m) + row * rows * sizeof(draw_colour));
}

// The same, in memory that we share
static bool say_shared(const ge_window *w, struct part p){
	const size_t bytes = p.width * sizeof(draw_colour);
	if(!wait_for_room() || shared == NULL){ // (each slot is used in turn, so then this one's been dealt with)
		return false;
	}
	session_draw_shared m = { .window = w->number, .x = p.x, .y = p.y, .width = p.width, .height = p.height, .slot = slot };
	u8 *to = shared + slot * GRAPHICS_SLOT_SIZE;
	for(int y = 0; y < p.height; y++){
		memcpy(to + y * bytes, row_of(w, &p, y), bytes);
	}
	slot = (slot + 1) % GRAPHICS_SLOTS;
	say(SESSION_DRAW_SHARED, &m, sizeof(m));
	return true;
}

// Rows that are many colours, in as many packets as they need
static void say_pixels(const ge_window *w, struct part p){
	if((size_t)p.width * p.height >= WORTH_SHARING && !asked && session.id != CAP_ALL){
		graphics_packet m = { GRAPHICS_SHARE, 0 };
		asked = ipc_reply(session, &m, sizeof(m), NULL, 0); // (we'll hear, some time after this)
	}
	const int most = SESSION_PIXELS_SHARED / p.width; // (a row of the widest window fits)
	while(p.height > 0 && shared != NULL){
		const struct part some = { p.x, p.y, p.width, (p.height < most) ? p.height : most };
		if(!say_shared(w, some)){
			break;
		}
		p.y += some.height;
		p.height -= some.height;
	}
	const int wide = (p.width < SESSION_PIXELS) ? p.width : SESSION_PIXELS, high = SESSION_PIXELS / wide;
	for(int y = 0; y < p.height; y += high){
		for(int x = 0; x < p.width; x += wide){
			say_draw(SESSION_DRAW, w, (struct part){
				p.x + x, p.y + y, (p.width - x < wide) ? p.width - x : wide, (p.height - y < high) ? p.height - y : high,
			});
		}
	}
}

void ge_changed(ge_window *w, int x, int y, int width, int height){
	const long right = (long)x + width, bottom = (long)y + height;
	struct part p = { (x < 0) ? 0 : x, (y < 0) ? 0 : y, 0, 0 };
	p.width = ((right < (long)w->picture.width) ? right : (long)w->picture.width) - p.x;
	p.height = ((bottom < (long)w->picture.height) ? bottom : (long)w->picture.height) - p.y;
	if(p.width <= 0 || p.height <= 0){
		return;
	}
	// Most of a window is usually rows of one colour, which only need to say which
	int from = 0; // the first that we haven't sent
	for(int row = 0; row < p.height;){
		const int same = same_rows(w, &p, row);
		if(same >= SAME_ROWS || same == p.height){
			if(from < row){
				say_pixels(w, (struct part){ p.x, p.y + from, p.width, row - from });
			}
			say_draw(SESSION_FILL, w, (struct part){ p.x, p.y + row, p.width, same });
			from = row + same;
		}
		row += (same > 0) ? same : 1;
	}
	if(from < p.height){
		say_pixels(w, (struct part){ p.x, p.y + from, p.width, p.height - from });
	}
}

void ge_show(ge_window *w){
	say_about(SESSION_SHOW, w);
}

// ---- Copying ----
bool ge_copy(const char *text, size_t length){
	static union packet p;
	size_t at = 0;
	if(length > SESSION_COPY_MAX){
		return false;
	}
	do{
		const size_t size = (length - at < SESSION_TEXT) ? length - at : SESSION_TEXT;
		p.text.number = 0;
		p.text.total = length;
		p.text.at = at;
		memcpy(p.text.text, text + at, size);
		say(SESSION_COPY, &p, sizeof(p.text) + size);
		at += size;
	}while(at < length);
	return true;
}

// The text from here on. (Whatever else happens until it comes is kept for ge_wait.) Returns how much of it there is
static size_t ask_text(union packet *answer, u32 at){
	session_paste m = { .at = at };
	pasted = answer;
	pasted_ok = false;
	say(SESSION_PASTE, &m, sizeof(m));
	while(!pasted_ok && __ge_receive(NULL)){
	}
	pasted = NULL;
	return pasted_ok ? answer->header.data_length - (sizeof(session_text) - sizeof(graphics_packet)) : 0;
}

char *ge_paste(void){
	static union packet p;
	char *text = NULL;
	size_t have = 0, size;
	u32 number = 0, total = 0;
	while((size = ask_text(&p, have)) > 0){
		if(have > 0 && (p.text.number != number || p.text.total != total)){ // (something else was copied since the last of these)
			free(text);
			text = NULL;
			have = 0;
			continue;
		}
		number = p.text.number;
		total = p.text.total;
		if(p.text.at != have || size > total - have || (text == NULL && (text = malloc((size_t)total + 1)) == NULL)){
			break;
		}
		memcpy(text + have, p.text.text, size);
		have += size;
		if(have == total){
			text[have] = '\0';
			return text;
		}
	}
	free(text);
	return NULL;
}
