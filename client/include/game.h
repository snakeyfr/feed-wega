// One shift at the facility: everything in it and how it is getting on.
#pragma once
#include "world.h"
#include "save.h"
#include "sound.h"

#define SECOND 60
#define HOUR (30 * SECOND)
#define HOW_HARD 2			// from 1, gentle, to 5
#define CRATES 12
#define ITEMS 24
#define PEOPLE 20			// in one online facility
#define STOCK_MOST 100			// portions of food, and as many of water
#define ICE_WATER 4			// that go into one piece of ice
#define ADMIN_LEVEL 3			// before they let you into administration
#define RAIDERS 4			// Maltigis at once, at most
#define ON_BELT 7			// things to eat at a time
#define CRATE_HALF FX(0.45)
#define EYE FX(1.66)
#define RIDE_TIME 100			// frames that food takes along his tongue
#define RIDE_YOU 80			// and that you do
#define WEGA_BIG FX(1.75)
#define FEED_COINS 3			// for each thing he is fed
#define WANT_COINS 15			// and when it is just what he was thinking of
#define FEED_XP 5
#define HEALTHY 1000
#define CRITICAL FX(15)			// satisfaction that sets off the siren

enum { FOOD, WATER };			// what a crate or barrel holds
enum { MEAL_BURGER, MEAL_DRUMSTICK, MEAL_CAKE, MEAL_HOTDOG, MEAL_PIZZA, MEAL_DONUT, MEAL_TACO, MEAL_SUSHI, MEAL_SUNDAE, MEAL_FRIES, MEAL_MELON, MEAL_STEAK, MEAL_FISH, MEAL_CHEESE, MEAL_APPLE, MEAL_PANCAKES, MEALS, ICE = MEALS };	// what comes along the belt
typedef enum { EVENT_NONE, EVENT_ATTACK, EVENT_POWER, EVENT_COOLING, EVENT_RAID } Event;
typedef enum { CRATE_NONE, CRATE_COMING, CRATE_REST, CRATE_HELD, CRATE_RAMP, CRATE_INTAKE, CRATE_HOLE } CrateState;	// the last three are on their way out: to be crushed, cooked, or poured away
typedef enum { ITEM_NONE, ITEM_FLYING, ITEM_LANDED, ITEM_BELT, ITEM_TONGUE } ItemState;
typedef enum { BRAIN_HOME, BRAIN_WARNING, BRAIN_BURST, BRAIN_HUNT, BRAIN_SNAP, BRAIN_GRAB } Brain;
typedef enum { RAID_NONE, RAID_RISE, RAID_HUNT, RAID_EATS, RAID_FROZEN, RAID_KILL, RAID_DIES, RAID_LEAVES } RaidState;
typedef enum { ACT_NONE, ACT_GRAB, ACT_DROP, ACT_TAKE, ACT_PICK, ACT_FEED, ACT_THROW, ACT_PUT, ACT_BREAKER, ACT_RIDE, ACT_ORDER, ACT_CLEAR, ACT_HONK, ACT_LIFT, ACT_SLOT, ACT_MACHINE, ACT_SMASH, ACT_CLIMB } Action;

typedef struct { CrateState state; u8 kind, holder; fx x, y, z, to_x, to_z; int heading, time; } Crate;	// holder counts online only
typedef struct { ItemState state; u8 kind; bool aimed; s8 at; fx x, y, z, vx, vy, vz; int time, flight; } Item;	// at is who it was thrown at: a Maltigi, -1 for Wega, -2 for the floor at vx, vz, or -3 for the crusher
typedef struct { RaidState state; fx x, z, to_x, to_z, speed; int heading, time, stride, guest; } Raider;	// guest: frames left for one out of the slot machine, who is not part of a raid

typedef struct {
	fx x, z, speed;
	int yaw, pitch, room, stride;
	int crate;				// being dragged, or -1
	u8 stack[5], count;			// what is in the hands; the last is used first
	Action action;
	int target;				// the crate or item the action is for
	int grabbed;				// frames since he got you, or 0; counts up from below 0 along his tongue
	fx eye;					// how high the eyes were when he got you
	int killed, killer, safe;		// frames since a Maltigi got you, which one, and frames they leave you alone
	int slime, climb;			// frames left of dripping, and of climbing out
	int puff;				// 0-1000, for running
	bool tired;				// until some of it is back
	bool up;				// on the second floor, or on the way there in the lift
	fx rise;				// how high the floor under you is
	fx lift;				// and how high your lift is
	bool riding;				// in it
	bool dried;				// has been in the freeze dryer, and not out of it yet
	int cold, frozen, zapped;		// frames in the cold store, and left of being a block of ice or a skeleton
	bool sewer;				// or on the way there
	int health, hurt;			// 0-HEALTHY, and frames since the last bite
	int duct;				// which part of the crawl along the belt behind the wall, or 0
	fx duck;				// how much lower than usual your eyes are
} Player;

typedef struct {
	int day, time;				// day is how hard it is
	fx hunger, happy, heat;			// 0-100, 0-100, and degrees
	int chance, check, quiet;		// percent, frames until the next roll, and since the last event
	Event event;
	int event_time;
	bool dark, cooling_out;
	int stock[2], making, hopper;		// portions in the kitchens, frames spent on the next meal, and the most they hold of each
	int machine;				// frames left of the ice machine being busy
	int refused;				// frames left of being told that administration is not for you yet
	int slot;				// frames since somebody pulled the lever of the slot machine, or 0
	int belt;				// quarters that the food belt is faster than usual, when there are many people
	u8 reels[3];
	int loose;				// frames left of a Maltigi being out of it
	int raid_wait;				// frames until the Maltigis may come again
	Crate crates[CRATES];
	Item items[ITEMS];
	Raider raiders[RAIDERS];
	Brain brain;
	int brain_time, calmed;			// calmed counts what he was fed while out
	fx goal_x, goal_z;
	fx tongue;				// how far out it is, 0-1
	int lump;				// frames since he swallowed something big
	int truck;				// frames until the next delivery
	int misery;				// frames spent at no satisfaction at all
	int want, want_time;			// what he is thinking of, and for how much longer
	int cash_time, cash, gained;		// frames left of showing what you were just paid, and how much XP
	int level_time;				// and of showing a new level
	int fed, deaths;
} Shift;

typedef enum { SHIFT_QUIT, SHIFT_LOST } Outcome;

extern Shift shift;
extern Player player;

Outcome shift_play(void);
void order_crates(void);
void breaker_reset(void);
void ride_tongue(void);				// you stepped on it
bool wega_loose(void);
int stocked(int source);			// portions of FOOD or WATER, in the kitchens and on the belt
fx tongue_at(fx along, fx *x, fx *y, fx *z);	// 0 at the tip to 1 at his mouth; returns how wide it is there
void event_heard(Event was, Event now);
CrateState crate_place(fx x, fx z);		// what a crate held here is over: CRATE_RAMP, CRATE_INTAKE, CRATE_HOLE or none
bool crate_ride(Crate *c);			// one frame of going in there; true once it is gone
bool crate_wanted(const Crate *c);		// the right thing in the right place
bool cleared(void);				// whether they let you into administration
void machine_on(void);				// the ice is on its way to the chute
void ice_out(Item *t, fx x, fx z);		// and here it comes, to land there
Item *spare_item(void);
void crushed(void);
void wega_follow(int heading, bool busy);	// online: a frame of being where the server says, at goal_x and goal_z
void wega_snack(bool crate);
void meal_draw(int kind, fx x, fx y, fx z, int heading, fx size, int room);
void wega_fed(int kind);			// the sights and sounds of it
void at_home(void);				// his moods while he sits in his pit
bool burst(void);				// one frame of bursting out of the pit; true when he lands
bool snap_back(void);				// and of being pulled back into it
void haul(void);				// how he looks and sounds as he drags himself along
void earn(int coins, int xp);
void think_again(void);			// of something else to eat
static inline int source_of(int kind) { return kind == ICE ? WATER : FOOD; }
static inline int hands(void) { return progress.gear >> GEAR_TRAY & 1 ? 5 : 3; }
static inline int portions(int kind) { return kind == FOOD ? 6 : 12; }		// in a crate, and in a barrel
static inline int stock_coins(int kind) { return kind == FOOD ? 5 : 20; }
static inline int stock_xp(int kind) { return kind == FOOD ? 5 : 20; }

void player_reset(void);
void player_step(void);
void player_act(void);				// does whatever player.action says
void player_do(Action a, int target);		// the same for any action; online, asks the server
void player_hold(int crate);			// takes hold of it, if there is room
void player_caught(int from);			// in his jaws; from below 0 starts on his tongue
void player_bitten(int by, int most);		// your health falls to this, if it was higher
void player_killed(int by);			// by a Maltigi; you are back in a moment
void steering(fx *ahead, fx *side, int *turn, int *tilt);	// what the buttons and the pen are asking for
void player_zap(void);				// the breaker sometimes bites
bool player_away(void);				// where nothing can get at you
void player_down(void);				// a frame of lying there
void player_camera(void);
void player_draw(void);				// what is in the hands
const char *action_name(Action a);

int slot_roll(void);				// where the reels will stop
void slot_pull(int faces);
void slot_step(void);
void slot_draw(void);
void slot_drop(Item *t, int kind, fx x, fx z);	// something falls out of it, to land there
bool slot_visitor(const Raider *r);		// this one is climbing out of it
void wega_cheer(fx amount);
void wega_provoke(void);			// sets him off, if nothing else is going on

void raid_begin(int count);
void raid_step(void);				// where the Maltigis go; only offline
void raid_animate(void);			// their steps and noises, wherever they are run
void raid_draw(void);
void raid_hit(int who, int kind);		// something thrown has reached one
static inline bool stunned(const Raider *r) { return r->state == RAID_EATS || r->state == RAID_FROZEN; }

void tune_now(void);				// whatever suits the place and the hour

void sewer_enter(void);				// down his throat first, then his stomach
bool sewer_inside(void);			// still inside him
bool sewer_black(int *how);			// climbing out into the dark
const char *sewer_hint(void);
void sewer_step(void);
void sewer_draw(void);
void sewer_map(bool fresh);

void panel_reset(void);
bool panel_on_air(void);			// online: the PA button is held
void panel_ask(void);				// online: whether to leave
bool panel_left(void);				// yes
void panel_step(void);				// draws the bottom screen and works its buttons
extern bool on_pause;
bool panel_aside(void);				// it asks nothing of you at the moment
const char *panel_hint(bool *urgent);		// what is on it in a few words, for consoles with only one screen; or NULL
bool panel_owns(int x, int y);			// this place is a button, so dragging there does not look around

void puff(fx x, fx y, fx z, int icon, int count);
void debris(fx x, fx z, int count);		// ceiling tiles come down
