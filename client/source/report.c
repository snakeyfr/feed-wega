// Online, behind START: everyone who is here, to mute somebody or report them to whoever
// runs the server. The game goes on meanwhile, so all of it works on a copy of the list.
#include "online.h"
#include "screens.h"

#define ROWS 6
#define ROW_TOP 33
#define ROW_HIGH 21
#define REASONS 5
#define LONG_WAIT (6 * SECOND)

typedef enum { PAGE_LIST, PAGE_PERSON, PAGE_SURE, PAGE_SENT } Page;
typedef struct { u8 who; Person p; fx far; } Entry;

static const Button back = {26, 163, 80, 18, "Back"}, more = {150, 163, 80, 18, "More"}, send = {114, 163, 116, 18, "Send the report"}, done = {88, 163, 80, 18, "Done"};
static const char *const reasons[REASONS] = {"Mean or rude", "Asks for private things", "Cheating", "A bad name", "Something else"};
static Page page;
static Entry list[PEOPLE];
static int count, from, chosen, reason, waited;
static bool answered;

static bool still_here(const Entry *e) {
	const Person *now = &people[e->who];
	return now->used && now->name == e->p.name && !strcmp(now->called, e->p.called);
}

static void title(const char *text) {
	icons_begin();
	icons_end();
	low_picture(PIC_BOARD);
	low_light(32, 32, 32);
	low_text(26, 19, text, UI_RED, -1);
	low_fill(24, 30, 208, 1, UI_RULE);
}

// Whoever spoke last comes first, since that is mostly who it is about, and then the nearest.
static void take_list(void) {
	count = from = 0;
	for (int i = 0; i < PEOPLE; i++) {
		if (!people[i].used) continue;
		Entry e = {.who = i, .p = people[i], .far = i == last_heard ? -1 : length2(people[i].x - player.x, people[i].z - player.z)};
		int at = count++;
		for (; at && list[at - 1].far > e.far; at--) list[at] = list[at - 1];
		list[at] = e;
	}
}

static Button row_button(int row) { return (Button){26, ROW_TOP + row * ROW_HIGH, 204, ROW_HIGH - 2, ""}; }
static Button reason_button(int i) { return (Button){28, 73 + i * 17, 200, 16, reasons[i]}; }
static const Button hush = {28, 35, 200, 18, "Mute"}, again = {28, 35, 200, 18, "Hear them again"};
static bool hushed(void) { return muted >> list[chosen].who & 1; }

static void draw(void) {
	char text[64];
	const Entry *e = &list[chosen];
	switch (page) {
	case PAGE_LIST:
		title("Mute or report someone");
		if (!count) low_text_centre(128, 88, "Nobody else is here.", UI_INK, -1);
		for (int i = 0; i < ROWS && from + i < count; i++) {
			const Entry *r = &list[from + i];
			Button b = row_button(i);
			button_draw(&b, UI_CREAM);
			low_text(b.x + 7, b.y + 5, person_called(&r->p), UI_INK, -1);
			if (muted >> r->who & 1) strcpy(text, "muted");
			else if (r->far < 0) strcpy(text, "spoke last");
			else sniprintf(text, sizeof(text), "level %d", r->p.level);
			low_text(b.x + b.w - 7 - text_width(text), b.y + 5, text, UI_BROWN, -1);
		}
		button_draw(&back, UI_AMBER);
		if (count > ROWS) button_draw(&more, UI_CREAM);
		break;
	case PAGE_PERSON:
		title(person_called(&e->p));
		button_draw(hushed() ? &again : &hush, UI_CREAM);
		low_text(30, 60, "Report them for:", UI_INK, -1);
		for (int i = 0; i < REASONS; i++) {
			Button b = reason_button(i);
			button_draw(&b, UI_CREAM);
		}
		button_draw(&back, UI_AMBER);
		break;
	case PAGE_SURE:
		title("Report");
		sniprintf(text, sizeof(text), "%s", person_called(&e->p));
		low_text_centre(128, 52, text, UI_RED, -1);
		low_text_centre(128, 66, reasons[reason], UI_INK, -1);
		low_paragraph(30, 92, 196, "Whoever runs this server will read it. The other player isn't told. You will stop hearing them.", UI_INK);
		button_draw(&back, UI_CREAM);
		button_draw(&send, UI_AMBER);
		break;
	case PAGE_SENT:
		title("Report");
		break;
	}
}

static void go(Page to) {
	page = to;
	draw();
}

static void outcome(void) {
	static const char *const says[] = {
		[REPORT_FAILED] = "The report did not get through. Please try again in a moment.",
		[REPORT_NOTED] = "Thank you. The report was sent, and you won't hear them any more.",
		[REPORT_ENOUGH] = "You have sent many reports today, so this one was not kept. You won't hear them any more.",
	};
	answered = true;
	low_clear(26, 60, 204, 60);
	low_paragraph(30, 66, 196, says[reported], UI_INK);
	button_draw(&done, UI_AMBER);
}

bool report_step(bool fresh) {
	if (fresh) take_list(), go(PAGE_LIST);
	switch (page) {
	case PAGE_LIST:
		if (button_hit(&back, 0)) return true;
		if (count > ROWS && button_hit(&more, 0)) from = from + ROWS < count ? from + ROWS : 0, draw();
		else for (int i = 0; i < ROWS && from + i < count; i++) {
			Button b = row_button(i);
			if (!button_hit(&b, 0)) continue;
			chosen = from + i;
			go(PAGE_PERSON);
			break;
		}
		break;
	case PAGE_PERSON:
		if (button_hit(&back, 0)) go(PAGE_LIST);
		else if (button_hit(&hush, 0)) {
			if (still_here(&list[chosen])) muted ^= 1 << list[chosen].who;
			draw();
		} else for (int i = 0; i < REASONS; i++) {
			Button b = reason_button(i);
			if (!button_hit(&b, 0)) continue;
			reason = i;
			go(PAGE_SURE);
			break;
		}
		break;
	case PAGE_SURE:
		if (button_hit(&back, 0)) go(PAGE_PERSON);
		else if (button_hit(&send, 0)) {
			const Entry *e = &list[chosen];
			if (still_here(e)) muted |= 1 << e->who;
			online_report(e->who, &e->p, reason);
			waited = 0, answered = false;
			go(PAGE_SENT);
			low_text_centre(128, 80, "Sending it...", UI_INK, -1);
		}
		break;
	case PAGE_SENT:
		if (reported == REPORT_SENDING && ++waited > LONG_WAIT) reported = REPORT_FAILED;
		if (reported != REPORT_SENDING && !answered) outcome();
		else if (answered && button_hit(&done, 0)) return true;
		break;
	}
	return false;
}
