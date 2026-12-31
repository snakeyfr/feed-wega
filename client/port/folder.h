// On some consoles the game is a folder full of files, not one big one. A patch for those is a
// list of what should be in it: a size, a fingerprint and a name on every line, the program first.
// Whatever is missing comes in next to the old files, as name.new. Once all of it is there the list
// is called patch.go, and then they change places. If the power goes in the middle of that, the
// list is still there, and the next start finishes it.
#pragma once
#include <stdbool.h>

#define FOLDER_LIST "patch.new"
#ifdef __WIIU__
#define FOLDER_PROGRAM "feed_wega.wuhb"
#elif defined __PSP__
#define FOLDER_PROGRAM "eboot.pbp"			// the Memory Stick makes no difference between small and capital letters
#else
#define FOLDER_PROGRAM "boot.dol"
#endif
#define FOLDER_GO "patch.go"
#define FOLDER_NAME 40

typedef struct { char name[FOLDER_NAME]; int size; unsigned char print[32]; } FolderFile;

const char *folder_line(const char *at, FolderFile *f);	// reads one line and gives the next, or NULL if it is not a proper one
void folder_beside(const char *name, const char *end, char *to, int size);
enum { FOLDER_FINE, FOLDER_DONE, FOLDER_AGAIN, FOLDER_STUCK, FOLDER_REFUSED };	// nothing to do; all new; all new but for the program that is running; it won't go; the running program can't be replaced, and all is as it was
int folder_finish(void);
