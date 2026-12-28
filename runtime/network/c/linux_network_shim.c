#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

static int32_t nira_net_sockaddr_extract(
	const struct sockaddr* sa,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	if (!sa) return -1;
	if (sa->sa_family == AF_INET) {
		const struct sockaddr_in* sin = (const struct sockaddr_in*)sa;
		if (outFamily) *outFamily = 4;
		if (outPort) *outPort = (int32_t)ntohs(sin->sin_port);
		if (outHost && hostCap > 0) {
			if (!inet_ntop(AF_INET, &sin->sin_addr, (char*)outHost, (socklen_t)hostCap)) {
				outHost[0] = '\0';
			}
		}
		return 0;
	}
	if (sa->sa_family == AF_INET6) {
		const struct sockaddr_in6* sin6 = (const struct sockaddr_in6*)sa;
		if (outFamily) *outFamily = 6;
		if (outPort) *outPort = (int32_t)ntohs(sin6->sin6_port);
		if (outHost && hostCap > 0) {
			if (!inet_ntop(AF_INET6, &sin6->sin6_addr, (char*)outHost, (socklen_t)hostCap)) {
				outHost[0] = '\0';
			}
		}
		return 0;
	}
	return -1;
}

uint8_t* nira_net_strerror(int32_t err) {
	int e = err < 0 ? -err : err;
	return (uint8_t*)strerror(e);
}

#ifndef MSG_NOSIGNAL
#define NIRA_SEND_FLAGS 0
#else
#define NIRA_SEND_FLAGS MSG_NOSIGNAL
#endif

static void nira_net_disable_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
	int yes = 1;
	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#else
	(void)fd;
#endif
}

int32_t nira_net_socket(int32_t family, int32_t socktype) {
	int af = (family == 6) ? AF_INET6 : AF_INET;
	int st = (socktype == 2) ? SOCK_DGRAM : SOCK_STREAM;
	int fd = socket(af, st, 0);
	if (fd < 0) return -errno;
	nira_net_disable_sigpipe(fd);
	return (int32_t)fd;
}

void nira_net_close(int32_t fd) {
	if (fd >= 0) {
		close((int)fd);
	}
}

int32_t nira_net_set_reuseaddr(int32_t fd, int32_t enabled) {
	int val = enabled ? 1 : 0;
	if (setsockopt((int)fd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val)) != 0) {
		return -errno;
	}
	return 0;
}

int32_t nira_net_set_nodelay(int32_t fd, int32_t enabled) {
	int val = enabled ? 1 : 0;
	if (setsockopt((int)fd, IPPROTO_TCP, TCP_NODELAY, &val, sizeof(val)) != 0) {
		return -errno;
	}
	return 0;
}

int32_t nira_net_set_nonblocking(int32_t fd, int32_t enabled) {
	int flags = fcntl((int)fd, F_GETFL, 0);
	if (flags < 0) return -errno;
	if (enabled) flags |= O_NONBLOCK;
	else flags &= ~O_NONBLOCK;
	if (fcntl((int)fd, F_SETFL, flags) != 0) return -errno;
	return 0;
}

int32_t nira_net_set_recv_timeout_ms(int32_t fd, int32_t ms) {
	struct timeval tv;
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	if (setsockopt((int)fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) {
		return -errno;
	}
	return 0;
}

int32_t nira_net_set_send_timeout_ms(int32_t fd, int32_t ms) {
	struct timeval tv;
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	if (setsockopt((int)fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) {
		return -errno;
	}
	return 0;
}

int32_t nira_net_parse_ip(uint8_t* ip, int32_t* outFamily) {
	if (!ip || !ip[0]) return 0;
	struct in_addr addr4;
	if (inet_pton(AF_INET, (const char*)ip, &addr4) == 1) {
		if (outFamily) *outFamily = 4;
		return 1;
	}
	struct in6_addr addr6;
	if (inet_pton(AF_INET6, (const char*)ip, &addr6) == 1) {
		if (outFamily) *outFamily = 6;
		return 1;
	}
	return 0;
}

uint8_t* nira_net_resolve_all(uint8_t* host, int32_t port, int64_t* outLen) {
	if (outLen) *outLen = 0;
	if (!host || !host[0]) return NULL;

	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return NULL;
	}

	size_t cap = 512;
	size_t len = 0;
	char* buf = (char*)malloc(cap);
	if (!buf) {
		freeaddrinfo(res);
		return NULL;
	}

	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		char ipBuf[INET6_ADDRSTRLEN];
		int fam = 0;
		if (p->ai_family == AF_INET) {
			const struct sockaddr_in* sin = (const struct sockaddr_in*)p->ai_addr;
			if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
			fam = 4;
		} else if (p->ai_family == AF_INET6) {
			const struct sockaddr_in6* sin6 = (const struct sockaddr_in6*)p->ai_addr;
			if (!inet_ntop(AF_INET6, &sin6->sin6_addr, ipBuf, sizeof(ipBuf))) continue;
			fam = 6;
		} else {
			continue;
		}

		size_t need = strlen(ipBuf) + 8;
		if (len + need >= cap) {
			cap *= 2;
			char* nb = (char*)realloc(buf, cap);
			if (!nb) break;
			buf = nb;
		}
		int n = snprintf(buf + len, cap - len, "%d|%s\n", fam, ipBuf);
		if (n > 0) len += (size_t)n;
	}

	freeaddrinfo(res);
	if (outLen) *outLen = (int64_t)len;
	return (uint8_t*)buf;
}

void nira_net_free(void* ptr) {
	free(ptr);
}

int32_t nira_net_tcp_connect(uint8_t* host, int32_t port, int32_t* outFamily) {
	if (!host || !host[0] || port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	struct addrinfo* res = NULL;
	int gai = getaddrinfo((const char*)host, portStr, &hints, &res);
	if (gai != 0 || !res) {
		return -EHOSTUNREACH;
	}

	int lastErr = ECONNREFUSED;
	int fd = -1;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (fd < 0) {
			lastErr = errno;
			continue;
		}
		if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
			fam = (p->ai_family == AF_INET6) ? 6 : 4;
			break;
		}
		lastErr = errno;
		close(fd);
		fd = -1;
	}

	freeaddrinfo(res);
	if (fd < 0) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)fd;
}

int32_t nira_net_tcp_listen(uint8_t* host, int32_t port, int32_t backlog, int32_t* outFamily) {
	if (port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	const char* node = (host && host[0]) ? (const char*)host : NULL;
	struct addrinfo* res = NULL;
	if (getaddrinfo(node, portStr, &hints, &res) != 0 || !res) {
		return -EADDRNOTAVAIL;
	}

	int lastErr = EADDRINUSE;
	int fd = -1;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (fd < 0) {
			lastErr = errno;
			continue;
		}
		int yes = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
		if (bind(fd, p->ai_addr, p->ai_addrlen) == 0) {
			if (listen(fd, backlog > 0 ? (int)backlog : 128) == 0) {
				fam = (p->ai_family == AF_INET6) ? 6 : 4;
				break;
			}
		}
		lastErr = errno;
		close(fd);
		fd = -1;
	}

	freeaddrinfo(res);
	if (fd < 0) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)fd;
}

int32_t nira_net_tcp_accept(
	int32_t listenFd,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	struct sockaddr_storage ss;
	socklen_t slen = sizeof(ss);
	int clientFd = -1;
	do {
		clientFd = accept((int)listenFd, (struct sockaddr*)&ss, &slen);
	} while (clientFd < 0 && errno == EINTR);
	if (clientFd < 0) return -errno;
	nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily);
	return (int32_t)clientFd;
}

int64_t nira_net_recv(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf || len <= 0) return 0;
	ssize_t r = 0;
	do {
		r = recv((int)fd, buf, (size_t)len, 0);
	} while (r < 0 && errno == EINTR);
	if (r < 0) return -(int64_t)errno;
	return (int64_t)r;
}

int64_t nira_net_send(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf || len <= 0) return 0;
	ssize_t w = 0;
	do {
		w = send((int)fd, buf, (size_t)len, NIRA_SEND_FLAGS);
	} while (w < 0 && errno == EINTR);
	if (w < 0) return -(int64_t)errno;
	return (int64_t)w;
}

int32_t nira_net_send_all(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf) return -EINVAL;
	int64_t total = 0;
	while (total < len) {
		ssize_t w = send((int)fd, buf + total, (size_t)(len - total), NIRA_SEND_FLAGS);
		if (w < 0) {
			if (errno == EINTR) continue;
			return -errno;
		}
		if (w == 0) return -EPIPE;
		total += (int64_t)w;
	}
	return 0;
}

int32_t nira_net_udp_bind(uint8_t* host, int32_t port, int32_t* outFamily) {
	if (port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;
	hints.ai_flags = AI_PASSIVE;

	const char* node = (host && host[0]) ? (const char*)host : NULL;
	struct addrinfo* res = NULL;
	if (getaddrinfo(node, portStr, &hints, &res) != 0 || !res) {
		return -EADDRNOTAVAIL;
	}

	int lastErr = EADDRINUSE;
	int fd = -1;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (fd < 0) {
			lastErr = errno;
			continue;
		}
		int yes = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
		if (bind(fd, p->ai_addr, p->ai_addrlen) == 0) {
			fam = (p->ai_family == AF_INET6) ? 6 : 4;
			break;
		}
		lastErr = errno;
		close(fd);
		fd = -1;
	}

	freeaddrinfo(res);
	if (fd < 0) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)fd;
}

int32_t nira_net_udp_connect(int32_t fd, uint8_t* host, int32_t port) {
	if (fd < 0 || !host || !host[0] || port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return -EHOSTUNREACH;
	}

	int rc = connect((int)fd, res->ai_addr, res->ai_addrlen);
	int err = errno;
	freeaddrinfo(res);
	if (rc != 0) return -err;
	return 0;
}

int64_t nira_net_udp_sendto(int32_t fd, uint8_t* buf, int64_t len, uint8_t* host, int32_t port) {
	if (fd < 0 || !buf || len < 0 || !host || !host[0]) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return -EHOSTUNREACH;
	}

	ssize_t w = sendto((int)fd, buf, (size_t)len, NIRA_SEND_FLAGS, res->ai_addr, res->ai_addrlen);
	int err = errno;
	freeaddrinfo(res);
	if (w < 0) return -(int64_t)err;
	return (int64_t)w;
}

int64_t nira_net_udp_recvfrom(
	int32_t fd,
	uint8_t* buf,
	int64_t len,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	if (fd < 0 || !buf || len <= 0) return -EINVAL;
	struct sockaddr_storage ss;
	socklen_t slen = sizeof(ss);
	ssize_t r = 0;
	do {
		r = recvfrom((int)fd, buf, (size_t)len, 0, (struct sockaddr*)&ss, &slen);
	} while (r < 0 && errno == EINTR);
	if (r < 0) return -(int64_t)errno;
	nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily);
	return (int64_t)r;
}

int32_t nira_net_local_addr(
	int32_t fd,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	struct sockaddr_storage ss;
	socklen_t slen = sizeof(ss);
	if (getsockname((int)fd, (struct sockaddr*)&ss, &slen) != 0) {
		return -errno;
	}
	if (nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily) != 0) {
		return -EINVAL;
	}
	return 0;
}

int32_t nira_net_remote_addr(
	int32_t fd,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	struct sockaddr_storage ss;
	socklen_t slen = sizeof(ss);
	if (getpeername((int)fd, (struct sockaddr*)&ss, &slen) != 0) {
		return -errno;
	}
	if (nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily) != 0) {
		return -EINVAL;
	}
	return 0;
}
