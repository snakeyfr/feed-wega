// The internet, by way of the usual sockets.
#include "net.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __WIIU__					// the console's own functions: the library's do not go with this C library
#define NATIVE(what) __rplwrap_##what
struct hostent *NATIVE(gethostbyname)(const char *name);
int NATIVE(socket)(int domain, int type, int protocol);
int NATIVE(connect)(int s, const struct sockaddr *to, socklen_t size);
int NATIVE(send)(int s, const void *data, size_t size, int flags);
int NATIVE(recv)(int s, void *data, size_t size, int flags);
int NATIVE(setsockopt)(int s, int level, int what, const void *value, socklen_t size);
int NATIVE(socketclose)(int s);
int NATIVE(socketlasterr)(void);
#define gethostbyname NATIVE(gethostbyname)
#define socket(a, b, c) NATIVE(socket)(a, b, c)
#define connect NATIVE(connect)
#define send NATIVE(send)
#define recv NATIVE(recv)
#define close NATIVE(socketclose)
static bool busy(void) { return NATIVE(socketlasterr)() == 6; }		// it would have to wait
static void never_wait(int s) { const int yes = 1; NATIVE(setsockopt)(s, SOL_SOCKET, SO_NONBLOCK, &yes, sizeof(yes)); }
#else
static bool busy(void) { return errno == EWOULDBLOCK || errno == EAGAIN; }
static void never_wait(int s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
#endif

bool link_begin(void) { return hw_net(true); }
int link_joined(void) { return hw_net_joined(); }
void link_end(void) { hw_net(false); }

int link_call(const char *host, int port, const char *request, int size) {
	struct hostent *found = gethostbyname(host);
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) return -2;
	struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
	if (found && found->h_addr_list[0]) memcpy(&to.sin_addr, found->h_addr_list[0], 4);
	else to.sin_addr.s_addr = inet_addr(SERVER_SPARE);
	bool good = connect(s, (struct sockaddr *)&to, sizeof(to)) >= 0;
	for (int sent = 0; good && sent < size;) {
		int n = send(s, request + sent, size - sent, 0);
		if (n <= 0) good = false;
		else sent += n;
	}
	if (!good) {
		close(s);
		return -2;
	}
	never_wait(s);
	return s;
}

int link_take(int s, void *to, int most) {
	int n = recv(s, to, most, 0);
	return n > 0 ? n : n < 0 && busy() ? 0 : -1;
}

int link_give(int s, const void *data, int size) {
	int n = send(s, data, size, 0);
	return n > 0 ? n : n < 0 && busy() ? 0 : -1;
}

void link_close(int s) { close(s); }
