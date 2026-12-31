// Playing with others: the shift as the server tells it, everyone else in the facility,
// their voices, and the screens for getting there.
#pragma once
#include "game.h"

typedef struct {
	bool used, seen;
	u8 name, flags, carry;			// what is in the hands: how many, times 8, plus the one on top
	u8 level;
	u8 device;				// the console they are on, as in port/hw.h, or 0
	char called[NAME_LONGEST + 1];		// empty for a guest, who has only a made-up name
	bool friendly;
	fx x, y, z, to_x, to_z, speed;
	int yaw, to_yaw, stride;
	int waving, talking;			// frames left of each
} Person;

enum { PERSON_SEWER = 1, PERSON_CLIMB = 2, PERSON_UP = 4, PERSON_EATEN = 8, PERSON_DRAGS = 16, PERSON_SLIME = 32, PERSON_AWAY = 64, PERSON_TALK = 128 };

extern bool online;				// in a shift on the server
extern Person people[PEOPLE];
extern int people_count;			// with you

void online_enter(int facility, const char *token);	// knocks on the door; token may be empty
int online_waiting(void);			// once a frame: 1 when in, -1 if not let in
void online_begin(void);			// a new shift
void online_step(void);				// once a frame, in place of running the shift here
void online_idle(void);				// once a frame in between shifts
void online_act(Action a, int target);
void online_stop(void);				// back out of the facility, still on the line
void online_leave(void);
const char *online_why(void);			// why it ended, or NULL if you left
const char *person_name(int name);
const char *person_called(const Person *p);
void people_draw(void);
void people_names(void);			// over the picture, sharp however far they are

// Who has fed him the most, best first.
typedef struct { char name[16]; u32 fed; } Score;
enum { SCORES_EVER, SCORES_HERE, SCORES_TODAY, SCORES = 10 };	// ever and today are of people with accounts
extern Score scores[3][SCORES];
bool score_mine(const Score *s);

// Reports, to whoever runs the server.
typedef enum { REPORT_FAILED, REPORT_NOTED, REPORT_ENOUGH, REPORT_SENDING } Reported;
extern Reported reported;			// how the last one fared
void online_report(int who, const Person *p, int reason);
bool report_step(bool fresh);			// the pages for it, on the bottom screen; true once you are done

// Push to talk.
void voices_reset(void);
void voices_step(bool talk, bool loud);		// once a frame; loud goes to the whole facility
void voices_hear(int who, bool loud, const u8 *data, int size);
void voices_draw(int y);				// who is talking
bool voices_on_air(void);
extern bool live_voice;				// the server allows it
extern u32 muted;				// a bit for each person
extern int last_heard;				// who spoke last, or -1

void feedback_page(void);			// from the title: a few words to whoever makes the game
void lobby(void);				// everything from joining the Wi-Fi to leaving again
void update_check(void);
bool lobby_friend(const char *name);
void lobby_keep(void);				// tells the server how much XP and money you have
#ifdef PORT
bool hd_run(void);			// gets the HD visuals and audio; true once all of it is there
void hd_page(void);			// about them, from the settings
#endif
bool patch_run(int version, int size, const char *name, const char *news);	// true if it was installed
