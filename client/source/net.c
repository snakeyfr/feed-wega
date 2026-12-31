#include "net.h"
#include "server.h"
#ifdef LOCAL_SERVER			// for trying things out
#undef SERVER_HOST
#undef SERVER_PORT
#define SERVER_HOST "127.0.0.1"
#if LOCAL_SERVER > 1
#define SERVER_PORT LOCAL_SERVER
#else
#define SERVER_PORT 8787
#endif
#endif
#include <stdlib.h>
#include <strings.h>

#define IN_SIZE 8192
#define OUT_SIZE 4096
#define PATIENCE (15 * 60)		// frames without a word before giving up

static NetState state;
static bool is_socket, answered;	// answered: the headers are in
static int line = -1, length, quiet;		// line: none yet, and 0 would be a real one
static const char *trouble = "";
static u8 in[IN_SIZE], out[OUT_SIZE];
static int in_have, out_have;

// Looking up the address and calling can take seconds, so a second thread does it.
static Thread caller;
static u8 caller_stack[6144] ALIGN(8);
static char request[640];
static int request_size;
static volatile bool calling;
static volatile int called;
static bool unwanted;

static int call_thread(void *arg) {
	called = link_call(SERVER_HOST, SERVER_PORT, request, request_size);
	calling = false;
	return 0;
}

bool net_begin(void) { return link_begin(); }
int net_joined(void) { return link_joined(); }
void net_end(void) {
	net_hang_up();
	link_end();
}

static NetState fail(const char *why) {
#ifndef PORT
	if (!answered && link_in_fours()) why = "The DS reaches the Wii, but the Wii can't reach the server. In Wii Settings, Internet, its wired connection has to be the one in use.";
#endif
	net_hang_up();
	trouble = why;
	return state = NET_FAILED;
}

static void begin_call(void) {
	in_have = out_have = quiet = 0;
	length = -1;
	answered = unwanted = false;
	calling = true;
	threadPrepare(&caller, call_thread, NULL, caller_stack + sizeof(caller_stack), MAIN_THREAD_PRIO + 1);
	threadAttachLocalStorage(&caller, NULL);
	threadStart(&caller);
}

void net_call(const char *path, bool socket) {
	net_hang_up();
	is_socket = socket;
	for (int pad = 0; pad < 4; pad++) {		// a multiple of four bytes, for link_in_fours
		request_size = sniprintf(request, sizeof(request), socket ? "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: FeedWega/%d%.*s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: RmVlZFdlZ2FGZWVkV2VnYQ==\r\n\r\n"
			: "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: FeedWega/%d%.*s\r\nConnection: close\r\n\r\n", path, SERVER_HOST, GAME_VERSION, pad, "   ");
		if (request_size % 4 == 0) break;
	}
	line = -1;
	trouble = "";
	state = NET_CALLING;
	if (!calling && !unwanted) begin_call();	// or once the last one gives up
}

void net_hang_up(void) {
	if (state == NET_CALLING && line < 0) unwanted = true;
	else if (line >= 0) link_close(line);
	line = -1;
	state = NET_OFF;
}

int net_length(void) { return length; }
const char *net_trouble(void) { return trouble; }

static bool frame_out(int code, const void *data, int size);
static void give(void) {
	if (!out_have) return;
#ifndef PORT
	// What it loses is sent again, but only half a second later. A word that means nothing fills it up.
	if (is_socket && answered && out_have % 4 && link_in_fours()) frame_out(10, "\0\0", (4 - (out_have + 6) % 4) % 4);
#endif
	int n = link_give(line, out, out_have);
	if (n < 0) fail("The line went dead.");
	else if (n) memmove(out, out + n, out_have -= n);
}

static void take(void) {
	if (in_have == IN_SIZE) return;
	int n = link_take(line, in + in_have, IN_SIZE - in_have);
	if (n > 0) in_have += n, quiet = 0;
	else if (n < 0) {
		link_close(line);
		line = -1;
		if (is_socket || !answered) fail("The line went dead.");
		else state = NET_DONE;
	} else if (++quiet > PATIENCE) fail("The server has gone quiet.");
}

// Once the blank line after the headers is here, takes them off the front.
static void answer(void) {
	for (int i = 0; i + 4 <= in_have; i++) {
		if (memcmp(in + i, "\r\n\r\n", 4)) continue;
		in[i] = 0;
		int code = 0;
		const char *text = (const char *)in, *space = strchr(text, ' ');
		if (space) code = strtol(space, NULL, 10);
		for (const char *at = text; (at = strchr(at, '\n')); ) if (!strncasecmp(++at, "Content-Length:", 15)) length = strtol(at + 15, NULL, 10);
		memmove(in, in + i + 4, in_have -= i + 4);
		answered = true;
		if (code == (is_socket ? 101 : 200)) state = NET_OPEN;
		else fail(code == 429 || code == 1027 ? "The server has had enough for today. Try tomorrow." : "The server is not itself. Try again later.");
		return;
	}
	if (in_have > IN_SIZE - 512) fail("The server made no sense.");
}

NetState net_step(void) {
	if (unwanted && !calling) {		// a call nobody wants any more has got through
		if (called >= 0) link_close(called);
		unwanted = false;
		if (state == NET_CALLING) begin_call();
	}
	if (state == NET_CALLING && line < 0 && !calling && !unwanted) {
		if (called < 0) return fail(called == -1 ? "Could not find the server." : "The server does not answer.");
		line = called;
	}
	if (line < 0) return state;
	give();
	if (line >= 0) take();
	if (state == NET_CALLING && line >= 0) answer();
	return state;
}

// -------------------------------------------------------------- messages
static bool frame_out(int code, const void *data, int size) {
	int head = size < 126 ? 2 : 4;
	if (line < 0 || out_have + size + head + 4 > OUT_SIZE) return false;
	u8 *to = out + out_have, *mask = to + head;
	const u8 *from = data;
	to[0] = 0x80 | code;
	to[1] = 0x80 | (size < 126 ? size : 126);
	if (head == 4) to[2] = size >> 8, to[3] = size;
	u32 r = rnd();
	memcpy(mask, &r, 4);
	for (int i = 0; i < size; i++) mask[4 + i] = from[i] ^ mask[i & 3];
	out_have += head + 4 + size;
	return true;
}

bool net_send(const void *data, int size) { return state == NET_OPEN && is_socket && frame_out(2, data, size); }

int net_read(void *to, int most) {
	if (!is_socket) {
		if (state != NET_OPEN && state != NET_DONE) return 0;
		int n = mini(most, in_have);
		memcpy(to, in, n);
		memmove(in, in + n, in_have -= n);
		return n;
	}
	while (state == NET_OPEN && in_have >= 2) {
		int code = in[0] & 15, size = in[1] & 127, head = 2;
		if (size == 126) {
			if (in_have < 4) return 0;
			size = in[2] << 8 | in[3], head = 4;
		} else if (size == 127) return fail("The server made no sense."), 0;
		if (size + head > IN_SIZE) return fail("The server made no sense."), 0;
		if (in_have < head + size) return 0;
		int n = code == 2 ? mini(size, most) : 0;
		memcpy(to, in + head, n);
		if (code == 9) frame_out(10, in + head, mini(size, 125));
		memmove(in, in + head + size, in_have -= head + size);
		if (code == 8) return fail("The server hung up."), 0;
		if (n) return n;
	}
	return 0;
}
