// The Wii's sockets, which say what went wrong in what they give back.
#include <errno.h>
#include <fcntl.h>
#include <network.h>
#include <stdbool.h>
#include <string.h>
#include "../../port/hw.h"

#define AT_ONCE 4				// what the system calls O_NONBLOCK
#define SPARE "104.21.79.237"			// as in net.h

bool link_begin(void) { return hw_net(true); }
int link_joined(void) { return hw_net_joined(); }
void link_end(void) { hw_net(false); }

int link_call(const char *host, int port, const char *request, int size) {
	struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
	if (!inet_aton(host, &to.sin_addr)) {
		struct hostent *found = net_gethostbyname(host);
		if (found && found->h_addr_list[0]) memcpy(&to.sin_addr, found->h_addr_list[0], 4);
		else to.sin_addr.s_addr = inet_addr(SPARE);
	}
	int s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP), now = 1;
	if (s < 0) return -2;
	bool good = net_connect(s, (struct sockaddr *)&to, sizeof(to)) >= 0;
	net_setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &now, sizeof(now));
	for (int sent = 0; good && sent < size;) {
		int n = net_send(s, request + sent, size - sent, 0);
		if (n <= 0) good = false;
		else sent += n;
	}
	if (!good) {
		net_close(s);
		return -2;
	}
	net_fcntl(s, F_SETFL, net_fcntl(s, F_GETFL, 0) | AT_ONCE);
	return s;
}

int link_take(int s, void *to, int most) {
	int n = net_recv(s, to, most, 0);
	return n > 0 ? n : n == -EAGAIN || n == -EWOULDBLOCK ? 0 : -1;
}

int link_give(int s, const void *data, int size) {
	int n = net_send(s, data, size, 0);
	return n > 0 ? n : n == -EAGAIN || n == -EWOULDBLOCK ? 0 : -1;
}

void link_close(int s) { net_close(s); }
