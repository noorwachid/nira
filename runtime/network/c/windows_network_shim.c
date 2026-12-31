#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__TINYC__)
#define NIRA_NET_TLS
#elif defined(_MSC_VER)
#define NIRA_NET_TLS __declspec(thread)
#else
#define NIRA_NET_TLS _Thread_local
#endif

static NIRA_NET_TLS char g_net_err_buf[256];
static volatile LONG nira_wsa_inited = 0;

static void nira_net_ensure_wsa(void) {
	if (InterlockedCompareExchange(&nira_wsa_inited, 1, 0) == 0) {
		WSADATA wsa;
		WSAStartup(MAKEWORD(2, 2), &wsa);
		InterlockedExchange(&nira_wsa_inited, 2);
	} else {
		while (InterlockedCompareExchange(&nira_wsa_inited, 2, 2) != 2) {
			Sleep(0);
		}
	}
}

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
			if (!inet_ntop(AF_INET, (void*)&sin->sin_addr, (char*)outHost, (socklen_t)hostCap)) {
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
			if (!inet_ntop(AF_INET6, (void*)&sin6->sin6_addr, (char*)outHost, (socklen_t)hostCap)) {
				outHost[0] = '\0';
			}
		}
		return 0;
	}
	return -1;
}

uint8_t* nira_net_strerror(int32_t err) {
	int e = err < 0 ? -err : err;
	if (e >= 10000) {
		DWORD n = FormatMessageA(
			FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			NULL,
			(DWORD)e,
			MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			g_net_err_buf,
			(DWORD)sizeof(g_net_err_buf),
			NULL
		);
		if (n > 0) {
			while (n > 0 && (g_net_err_buf[n - 1] == '\r' || g_net_err_buf[n - 1] == '\n' || g_net_err_buf[n - 1] == ' ')) {
				g_net_err_buf[--n] = '\0';
			}
			return (uint8_t*)g_net_err_buf;
		}
	}
	const char* s = strerror(e);
	if (s) snprintf(g_net_err_buf, sizeof(g_net_err_buf), "%s", s);
	else snprintf(g_net_err_buf, sizeof(g_net_err_buf), "WSA error %d", e);
	return (uint8_t*)g_net_err_buf;
}

int32_t nira_net_socket(int32_t family, int32_t socktype) {
	nira_net_ensure_wsa();
	int af = (family == 6) ? AF_INET6 : AF_INET;
	int st = (socktype == 2) ? SOCK_DGRAM : SOCK_STREAM;
	SOCKET s = socket(af, st, 0);
	if (s == INVALID_SOCKET) return -(int32_t)WSAGetLastError();
	return (int32_t)s;
}

void nira_net_close(int32_t fd) {
	if (fd >= 0) {
		closesocket((SOCKET)fd);
	}
}

int32_t nira_net_shutdown_write(int32_t fd) {
	if (fd < 0) return -EBADF;
	if (shutdown((SOCKET)fd, SD_SEND) != 0) return -(int32_t)WSAGetLastError();
	return 0;
}

int32_t nira_net_set_reuseaddr(int32_t fd, int32_t enabled) {
	int val = enabled ? 1 : 0;
	if (setsockopt((SOCKET)fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&val, sizeof(val)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_reuseport(int32_t fd, int32_t enabled) {
	(void)fd; (void)enabled;
	return -ENOSYS;
}

int32_t nira_net_set_nodelay(int32_t fd, int32_t enabled) {
	int val = enabled ? 1 : 0;
	if (setsockopt((SOCKET)fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&val, sizeof(val)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_keepalive(int32_t fd, int32_t enabled, int32_t delaySec) {
	(void)delaySec;
	int val = enabled ? 1 : 0;
	if (setsockopt((SOCKET)fd, SOL_SOCKET, SO_KEEPALIVE, (const char*)&val, sizeof(val)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_nonblocking(int32_t fd, int32_t enabled) {
	u_long mode = enabled ? 1 : 0;
	if (ioctlsocket((SOCKET)fd, FIONBIO, &mode) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_recv_timeout_ms(int32_t fd, int32_t ms) {
	DWORD tv = (DWORD)(ms > 0 ? ms : 0);
	if (setsockopt((SOCKET)fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_send_timeout_ms(int32_t fd, int32_t ms) {
	DWORD tv = (DWORD)(ms > 0 ? ms : 0);
	if (setsockopt((SOCKET)fd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_broadcast(int32_t fd, int32_t enabled) {
	int val = enabled ? 1 : 0;
	if (setsockopt((SOCKET)fd, SOL_SOCKET, SO_BROADCAST, (const char*)&val, sizeof(val)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_set_multicast_ttl(int32_t fd, int32_t ttl) {
	DWORD val = (DWORD)ttl;
	if (setsockopt((SOCKET)fd, IPPROTO_IP, IP_MULTICAST_TTL, (const char*)&val, sizeof(val)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_join_multicast(int32_t fd, uint8_t* groupAddr) {
	if (fd < 0 || !groupAddr || !groupAddr[0]) return -EINVAL;
	struct ip_mreq mreq;
	memset(&mreq, 0, sizeof(mreq));
	if (inet_pton(AF_INET, (const char*)groupAddr, &mreq.imr_multiaddr) != 1) return -EINVAL;
	mreq.imr_interface.s_addr = htonl(INADDR_ANY);
	if (setsockopt((SOCKET)fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char*)&mreq, sizeof(mreq)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_leave_multicast(int32_t fd, uint8_t* groupAddr) {
	if (fd < 0 || !groupAddr || !groupAddr[0]) return -EINVAL;
	struct ip_mreq mreq;
	memset(&mreq, 0, sizeof(mreq));
	if (inet_pton(AF_INET, (const char*)groupAddr, &mreq.imr_multiaddr) != 1) return -EINVAL;
	mreq.imr_interface.s_addr = htonl(INADDR_ANY);
	if (setsockopt((SOCKET)fd, IPPROTO_IP, IP_DROP_MEMBERSHIP, (const char*)&mreq, sizeof(mreq)) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	return 0;
}

int32_t nira_net_parse_ip(uint8_t* ip, int32_t* outFamily) {
	nira_net_ensure_wsa();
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
	nira_net_ensure_wsa();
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
			if (!inet_ntop(AF_INET, (void*)&sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
			fam = 4;
		} else if (p->ai_family == AF_INET6) {
			const struct sockaddr_in6* sin6 = (const struct sockaddr_in6*)p->ai_addr;
			if (!inet_ntop(AF_INET6, (void*)&sin6->sin6_addr, ipBuf, sizeof(ipBuf))) continue;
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
	nira_net_ensure_wsa();
	if (!host || !host[0] || port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return -WSAEHOSTUNREACH;
	}

	int lastErr = WSAECONNREFUSED;
	SOCKET s = INVALID_SOCKET;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (s == INVALID_SOCKET) {
			lastErr = WSAGetLastError();
			continue;
		}
		if (connect(s, p->ai_addr, (int)p->ai_addrlen) == 0) {
			fam = (p->ai_family == AF_INET6) ? 6 : 4;
			break;
		}
		lastErr = WSAGetLastError();
		closesocket(s);
		s = INVALID_SOCKET;
	}

	freeaddrinfo(res);
	if (s == INVALID_SOCKET) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)s;
}

int32_t nira_net_tcp_listen(uint8_t* host, int32_t port, int32_t backlog, int32_t* outFamily) {
	nira_net_ensure_wsa();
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
		return -WSAEADDRNOTAVAIL;
	}

	int lastErr = WSAEADDRINUSE;
	SOCKET s = INVALID_SOCKET;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (s == INVALID_SOCKET) {
			lastErr = WSAGetLastError();
			continue;
		}
		int yes = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
		if (bind(s, p->ai_addr, (int)p->ai_addrlen) == 0) {
			if (listen(s, backlog > 0 ? (int)backlog : 128) == 0) {
				fam = (p->ai_family == AF_INET6) ? 6 : 4;
				break;
			}
		}
		lastErr = WSAGetLastError();
		closesocket(s);
		s = INVALID_SOCKET;
	}

	freeaddrinfo(res);
	if (s == INVALID_SOCKET) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)s;
}

int32_t nira_net_tcp_accept(
	int32_t listenFd,
	uint8_t* outHost,
	int32_t hostCap,
	int32_t* outPort,
	int32_t* outFamily
) {
	struct sockaddr_storage ss;
	int slen = (int)sizeof(ss);
	SOCKET client = accept((SOCKET)listenFd, (struct sockaddr*)&ss, &slen);
	if (client == INVALID_SOCKET) return -(int32_t)WSAGetLastError();
	nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily);
	return (int32_t)client;
}

int64_t nira_net_recv(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf || len <= 0) return 0;
	int r = recv((SOCKET)fd, (char*)buf, (int)len, 0);
	if (r == SOCKET_ERROR) return -(int64_t)WSAGetLastError();
	return (int64_t)r;
}

int64_t nira_net_send(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf || len <= 0) return 0;
	int w = send((SOCKET)fd, (const char*)buf, (int)len, 0);
	if (w == SOCKET_ERROR) return -(int64_t)WSAGetLastError();
	return (int64_t)w;
}

int32_t nira_net_send_all(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0 || !buf) return -EINVAL;
	int64_t total = 0;
	while (total < len) {
		int w = send((SOCKET)fd, (const char*)(buf + total), (int)(len - total), 0);
		if (w == SOCKET_ERROR) return -(int32_t)WSAGetLastError();
		if (w == 0) return -WSAECONNRESET;
		total += (int64_t)w;
	}
	return 0;
}

int64_t nira_net_try_send(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0) return -EBADF;
	if (!buf || len <= 0) return 0;
	u_long nb = 1;
	ioctlsocket((SOCKET)fd, FIONBIO, &nb);
	int w = send((SOCKET)fd, (const char*)buf, (int)len, 0);
	int err = (w == SOCKET_ERROR) ? WSAGetLastError() : 0;
	nb = 0;
	ioctlsocket((SOCKET)fd, FIONBIO, &nb);
	if (w == SOCKET_ERROR) return -(int64_t)err;
	return (int64_t)w;
}

int64_t nira_net_try_send_all(int32_t fd, uint8_t* buf, int64_t len) {
	if (fd < 0) return -EBADF;
	if (!buf || len <= 0) return 0;
	u_long nb = 1;
	ioctlsocket((SOCKET)fd, FIONBIO, &nb);
	int64_t total = 0;
	int err = 0;
	while (total < len) {
		int w = send((SOCKET)fd, (const char*)(buf + total), (int)(len - total), 0);
		if (w > 0) { total += (int64_t)w; continue; }
		err = (w == SOCKET_ERROR) ? WSAGetLastError() : WSAECONNRESET;
		break;
	}
	nb = 0;
	ioctlsocket((SOCKET)fd, FIONBIO, &nb);
	if (total > 0) {
		if (err == 0 || err == WSAEWOULDBLOCK) return total;
		return -(int64_t)err;
	}
	return err != 0 ? -(int64_t)err : 0;
}

int32_t nira_net_udp_bind(uint8_t* host, int32_t port, int32_t* outFamily) {
	nira_net_ensure_wsa();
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
		return -WSAEADDRNOTAVAIL;
	}

	int lastErr = WSAEADDRINUSE;
	SOCKET s = INVALID_SOCKET;
	int fam = 4;
	for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
		s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (s == INVALID_SOCKET) {
			lastErr = WSAGetLastError();
			continue;
		}
		int yes = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
		if (bind(s, p->ai_addr, (int)p->ai_addrlen) == 0) {
			fam = (p->ai_family == AF_INET6) ? 6 : 4;
			break;
		}
		lastErr = WSAGetLastError();
		closesocket(s);
		s = INVALID_SOCKET;
	}

	freeaddrinfo(res);
	if (s == INVALID_SOCKET) return -lastErr;
	if (outFamily) *outFamily = fam;
	return (int32_t)s;
}

int32_t nira_net_udp_connect(int32_t fd, uint8_t* host, int32_t port) {
	nira_net_ensure_wsa();
	if (fd < 0 || !host || !host[0] || port < 0 || port > 65535) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return -WSAEHOSTUNREACH;
	}

	int rc = connect((SOCKET)fd, res->ai_addr, (int)res->ai_addrlen);
	int err = WSAGetLastError();
	freeaddrinfo(res);
	if (rc != 0) return -err;
	return 0;
}

int64_t nira_net_udp_sendto(int32_t fd, uint8_t* buf, int64_t len, uint8_t* host, int32_t port) {
	nira_net_ensure_wsa();
	if (fd < 0 || !buf || len < 0 || !host || !host[0]) return -EINVAL;
	char portStr[16];
	snprintf(portStr, sizeof(portStr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_DGRAM;

	struct addrinfo* res = NULL;
	if (getaddrinfo((const char*)host, portStr, &hints, &res) != 0 || !res) {
		return -WSAEHOSTUNREACH;
	}

	int w = sendto((SOCKET)fd, (const char*)buf, (int)len, 0, res->ai_addr, (int)res->ai_addrlen);
	int err = WSAGetLastError();
	freeaddrinfo(res);
	if (w == SOCKET_ERROR) return -(int64_t)err;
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
	int slen = (int)sizeof(ss);
	int r = recvfrom((SOCKET)fd, (char*)buf, (int)len, 0, (struct sockaddr*)&ss, &slen);
	if (r == SOCKET_ERROR) return -(int64_t)WSAGetLastError();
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
	int slen = (int)sizeof(ss);
	if (getsockname((SOCKET)fd, (struct sockaddr*)&ss, &slen) != 0) {
		return -(int32_t)WSAGetLastError();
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
	int slen = (int)sizeof(ss);
	if (getpeername((SOCKET)fd, (struct sockaddr*)&ss, &slen) != 0) {
		return -(int32_t)WSAGetLastError();
	}
	if (nira_net_sockaddr_extract((const struct sockaddr*)&ss, outHost, hostCap, outPort, outFamily) != 0) {
		return -EINVAL;
	}
	return 0;
}
