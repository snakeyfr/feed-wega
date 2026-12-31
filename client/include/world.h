// Getting about: which room a place is in, what is in the way, and paths between rooms.
#pragma once
#include "plan.h"

int room_at(fx x, fx z);				// on the ground floor or below it; the nearest one if between rooms
int room_of(fx x, fx z, bool up);			// the same for either level
fx floor_at(fx x, fx z, bool up);			// how high the floor is there
bool level_at(fx x, fx z, bool up);			// whether that place is on the second floor, coming from up
bool can_stand(fx x, fx z, fx radius, bool crate);	// crates may also touch the ramp
bool stand_upstairs(fx x, fx z, fx radius);		// on the second floor
bool sewer_open(fx x, fx z, fx radius);
int nearest_node(fx x, fx z);
bool line_of_sight(fx ax, fx az, fx bx, fx bz);		// nothing but doorways between them
void world_init(void);
bool clear_way(fx ax, fx az, fx bx, fx bz, fx radius);	// could walk straight there
void steer(fx x, fx z, fx goal_x, fx goal_z, fx radius, fx *to_x, fx *to_z);	// where to walk to next on the way
int way_to(fx x, fx z, int goal, fx out[][2], int most);	// the nodes to go by, for drawing arrows: how many there are
fx walk_length(fx ax, fx az, fx bx, fx bz);

// What everybody wears.
#define SKIN RGB15(30, 24, 7)
#define SHIRT RGB15(3, 15, 27)
#define TROUSERS RGB15(17, 22, 8)
