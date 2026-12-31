// One connection to the server at a time: a plain web request, or a WebSocket to play on.
#pragma once
#include "common.h"

typedef enum { NET_OFF, NET_CALLING, NET_OPEN, NET_DONE, NET_FAILED } NetState;

bool net_begin(void);				// starts joining the access point the console knows
int net_joined(void);				// 1 once it has, -1 if it cannot
void net_end(void);

void net_call(const char *path, bool socket);	// anything still open is dropped
NetState net_step(void);			// once a frame while there is a call
int net_length(void);				// of what is coming, or -1 if it did not say
int net_read(void *to, int most);		// bytes that have come, or one whole message on a socket; 0 for none yet
bool net_send(const void *data, int size);	// one message; false if the line is too busy
void net_hang_up(void);
const char *net_trouble(void);			// why it failed, for people

// The console's own wireless, in link.c.
bool link_begin(void);
int link_joined(void);
void link_end(void);
#ifndef PORT
typedef struct { char name[33]; u8 bars, lock; } Spot;		// 0-3 bars; lock 0 is open to all, 1 is WEP and 2 is WPA
bool link_sets_up(void);			// whether this is a DS or DS Lite: the others have settings of their own for it
#define ASSISTANT "DS-Online"			// what DS-WiFi-Assistant calls its network, on a Wii or a computer
void link_look(bool assistant);			// starts looking for networks, or most of all for that one
int link_found(Spot *to, int most);		// how many there are, or -1 while it is still looking
bool link_join(int which, const char *key);	// one of those; false if that cannot be its password. link_joined tells how it goes
bool link_wii_full(void);			// it has no place left, and has to be started again
int link_times(void);				// how often a network let it in since the game was started
int link_step(int *why);				// how far it got: 1 found, 2 asked to be let in, 3 let in; and why it was not, as a number
bool link_wants_wii(void);				// whether the network it was set up for is that one
bool link_reached(void);			// after it went wrong: whether the network let us in, but gave no address
bool link_in_fours(void);			// a Wii with DS-WiFi-Assistant in between: it loses up to three bytes at the end of what is not a multiple of four
void link_remember(void);			// it worked: use this one from now on
#endif
#define SERVER_SPARE "104.21.79.237"		// one of Cloudflare's, for when the name cannot be looked up: any of them knows the way
int link_call(const char *host, int port, const char *request, int size);	// waits; the socket, or below 0
int link_take(int s, void *to, int most);	// bytes, 0 for none yet, below 0 once closed
int link_give(int s, const void *data, int size);	// bytes taken, 0 if busy, below 0 once closed
void link_close(int s);
