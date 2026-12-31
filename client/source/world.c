#include "world.h"

// ------------------------------------------------------------------ maths
static int eighth(fx part, fx whole) {			// arctangent up to 45 degrees
	fx r = whole ? divf32(part, whole) : 0;
	return fmul(r, 4096 + fmul(ONE - r, 1424));
}

int angle_of(fx across, fx along) {
	fx x = absi(across), y = absi(along);
	int a = x < y ? eighth(x, y) : TURN / 4 - eighth(y, x);
	if (along < 0) a = TURN / 2 - a;
	return across < 0 ? -a : a;
}

fx length2(fx dx, fx dz) { return sqrtf32(fmul(dx, dx) + fmul(dz, dz)); }

// ------------------------------------------------------------------ rooms
int room_of(fx x, fx z, bool up) {
	int best = 0;
	fx least = 0x7FFFFFFF;
	for (int i = 0; i < ROOM_COUNT; i++) {
		const RoomPlan *r = &room_plan[i];
		if (r->up != up) continue;
		fx dx = maxi(0, maxi(r->x0 - x, x - r->x1)), dz = maxi(0, maxi(r->z0 - z, z - r->z1));
		if (dx + dz < least) least = dx + dz, best = i;
		if (!least) break;
	}
	return best;
}

int room_at(fx x, fx z) { return room_of(x, z, false); }

static bool within(fx x, fx z, fx x0, fx z0, fx x1, fx z1) { return x >= x0 && x <= x1 && z >= z0 && z <= z1; }

fx floor_at(fx x, fx z, bool up) {
	if (up) return UPSTAIRS;
	for (int i = 0; i < SLOPE_COUNT; i++) {
		const Slope *s = &slopes[i];
		if (within(x, z, s->x0, s->z0, s->x1, s->z1))
			return s->from == s->to ? s->from : ease(s->from, s->to, s->along_z ? divf32(z - s->z0, s->z1 - s->z0) : divf32(x - s->x0, s->x1 - s->x0));
	}
	int room = room_at(x, z);
	return room == ROOM_PEN ? 0 : room_plan[room].low;
}

bool level_at(fx x, fx z, bool up) {
	for (int i = 0; i < DOOR_COUNT; i++) {		// halfway through a door at the top of some stairs
		const Door *d = &doors[i];
		if (d->window || room_plan[d->a].up == room_plan[d->b].up) continue;
		fx along = d->along_z ? z : x, past = (d->along_z ? x : z) - d->line - WALL_THICK / 2;
		if (along >= d->from && along <= d->to && absi(past) < FX(1)) return room_plan[past > 0 ? d->b : d->a].up;
	}
	return up;
}

static bool on_level(fx x, fx z, fx r, bool up) {
	for (int i = 0; i < ROOM_COUNT; i++) {
		const RoomPlan *p = &room_plan[i];
		if (p->up == up && i != ROOM_PEN && within(x, z, p->x0 + r, p->z0 + r, p->x1 - r, p->z1 - r)) return true;
	}
	for (int i = 0; i < DOOR_COUNT; i++) {
		const Door *d = &doors[i];
		if (d->window || i == DOOR_PIT || (room_plan[d->a].up != up && room_plan[d->b].up != up)) continue;
		fx a = d->line - r - 64, b = d->line + WALL_THICK + r + 64, c = d->from + r, e = d->to - r;
		if (d->along_z ? within(x, z, a, c, b, e) : within(x, z, c, a, e, b)) return true;
	}
	return false;
}

static bool on_floor(fx x, fx z, fx r) { return on_level(x, z, r, false); }

bool can_stand(fx x, fx z, fx r, bool crate) {
	if (!on_floor(x, z, r) || (crate && floor_at(x, z, false))) return false;	// no crates on the stairs
	for (int i = 0; i < SOLID_COUNT; i++) {
		if (crate && i < CRATES_OVER) continue;
		const fx *s = solids[i];
		if (x > s[0] - r && x < s[2] + r && z > s[1] - r && z < s[3] + r) return false;
	}
	return true;
}

// On the second floor: its rooms, and the lift at the top of its shaft.
bool stand_upstairs(fx x, fx z, fx r) {
	const Door *d = &doors[DOOR_LIFT];
	if (within(x, z, LIFT_X0 + r - 120, LIFT_Z0 - r - WALL_THICK, LIFT_X1 - r, LIFT_Z1 - r / 2) && (z > LIFT_Z0 + r || (x > d->from + r - 200 && x < d->to - r + 200))) return true;
	if (!on_level(x, z, r, true)) return false;
	for (int i = 0; i < SOLID_UP_COUNT; i++) if (x > solids_up[i][0] - r && x < solids_up[i][2] + r && z > solids_up[i][1] - r && z < solids_up[i][3] + r) return false;
	return true;
}

bool sewer_open(fx x, fx z, fx r) {
	for (int k = 0; k < 4; k++) {
		int c = divf32(x - SEWER_X + (k & 1 ? r : -r), SEWER_CELL) >> 12, w = divf32(z - SEWER_Z + (k & 2 ? r : -r), SEWER_CELL) >> 12;
		if (c < 0 || w < 0 || c >= SEWER_W || w >= SEWER_H || sewer_plan[w][c] == '#') return false;
	}
	return true;
}

bool line_of_sight(fx ax, fx az, fx bx, fx bz) {
	int steps = clampi(length2(bx - ax, bz - az) >> 11, 1, 80);	// every half metre
	for (int i = 0; i <= steps; i++)
		if (!on_floor(ax + (bx - ax) / steps * i, az + (bz - az) / steps * i, FX(0.05))) return false;
	return true;
}

// ------------------------------------------------------------------ paths
int nearest_node(fx x, fx z) {
	int best = 0, room = room_at(x, z);
	fx least = 0x7FFFFFFF;
	for (int i = 0; i < NODE_COUNT; i++) {
		fx d = length2(nodes[i][0] - x, nodes[i][1] - z);
		if (room_at(nodes[i][0], nodes[i][1]) != room) d += FX(100);
		if (d < least) least = d, best = i;
	}
	return best;
}

static fx far[NODE_COUNT][NODE_COUNT];			// the shortest way between every two nodes

void world_init(void) {
	for (int i = 0; i < NODE_COUNT; i++)
		for (int j = 0; j < NODE_COUNT; j++) far[i][j] = i == j ? 0 : FX(4000);
	for (int i = 0; i < PATH_COUNT; i++) {
		int a = paths[i][0], b = paths[i][1];
		far[a][b] = far[b][a] = length2(nodes[a][0] - nodes[b][0], nodes[a][1] - nodes[b][1]);
	}
	for (int k = 0; k < NODE_COUNT; k++)
		for (int i = 0; i < NODE_COUNT; i++)
			for (int j = 0; j < NODE_COUNT; j++) far[i][j] = mini(far[i][j], far[i][k] + far[k][j]);
}

bool clear_way(fx ax, fx az, fx bx, fx bz, fx radius) {
	bool clear = true;
	int steps = clampi(length2(bx - ax, bz - az) / FX(0.35), 1, 80);
	for (int i = 1; i <= steps && clear; i++) clear = can_stand(ax + (bx - ax) / steps * i, az + (bz - az) / steps * i, radius, false);
	return clear;
}

// The closest way point from which it can be walked to in a straight line.
static int node_before(fx x, fx z, fx radius) {
	int best = -1;
	fx least = FX(12);
	for (int i = 0; i < NODE_COUNT; i++) {
		fx d = length2(nodes[i][0] - x, nodes[i][1] - z);
		if (d < least && clear_way(nodes[i][0], nodes[i][1], x, z, radius)) least = d, best = i;
	}
	return best < 0 ? nearest_node(x, z) : best;
}

void steer(fx x, fx z, fx goal_x, fx goal_z, fx radius, fx *to_x, fx *to_z) {
	*to_x = goal_x;
	*to_z = goal_z;
	if (clear_way(x, z, goal_x, goal_z, radius)) return;
	int goal = node_before(goal_x, goal_z, radius), best = -1;
	fx least = 0x7FFFFFFF;
	for (int i = 0; i < NODE_COUNT; i++) {
		if (absi(nodes[i][0] - x) > FX(15) || absi(nodes[i][1] - z) > FX(15)) continue;
		fx away = length2(nodes[i][0] - x, nodes[i][1] - z), total = away + far[i][goal];
		if (total >= least || (away < FX(0.3) && i != goal) || !clear_way(x, z, nodes[i][0], nodes[i][1], radius)) continue;
		least = total;
		best = i;
	}
	if (best < 0) best = nearest_node(x, z);	// wedged in somewhere: head for open floor
	*to_x = nodes[best][0];
	*to_z = nodes[best][1];
}

int way_to(fx x, fx z, int goal, fx out[][2], int most) {
	fx tx, tz;
	int at = -1, n = 0;
	steer(x, z, nodes[goal][0], nodes[goal][1], FX(0.45), &tx, &tz);
	for (int i = 0; i < NODE_COUNT; i++) if (nodes[i][0] == tx && nodes[i][1] == tz) at = i;
	while (at >= 0 && n < most) {
		out[n][0] = nodes[at][0], out[n][1] = nodes[at][1], n++;
		if (at == goal) break;
		int next = -1;
		fx least = FX(1000);
		for (int i = 0; i < PATH_COUNT; i++) {
			int a = paths[i][0], b = paths[i][1], to = a == at ? b : b == at ? a : -1;
			if (to >= 0 && far[at][to] + far[to][goal] < least) least = far[at][to] + far[to][goal], next = to;
		}
		at = next;
	}
	return n;
}

fx walk_length(fx ax, fx az, fx bx, fx bz) { return far[nearest_node(ax, az)][nearest_node(bx, bz)] + length2(bx - ax, bz - az) / 8; }
