#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t nira_global_rng_mutex = PTHREAD_MUTEX_INITIALIZER;

int nira_random_platform_entropy(uint8_t *buf, size_t len) {
	size_t off = 0;
	while (off < len) {
		ssize_t n = getrandom(buf + off, len - off, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;
		}
		off += (size_t)n;
	}
	if (off == len) {
		return 0;
	}

	int fd = open("/dev/urandom", O_RDONLY);
	if (fd >= 0) {
		off = 0;
		while (off < len) {
			ssize_t n = read(fd, buf + off, len - off);
			if (n < 0) {
				if (errno == EINTR) {
					continue;
				}
				break;
			}
			if (n == 0) {
				break;
			}
			off += (size_t)n;
		}
		close(fd);
		if (off == len) {
			return 0;
		}
	}
	return -1;
}

uint64_t nira_random_platform_fallback_seed(const void *ptr) {
	struct timespec ts;
	uint64_t fallback = (uint64_t)(uintptr_t)ptr ^ ((uint64_t)getpid() << 32);
	if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
		fallback ^= ((uint64_t)ts.tv_sec * 1000000000ULL) ^ (uint64_t)ts.tv_nsec;
	}
	return fallback;
}

void nira_random_platform_lock(void) {
	pthread_mutex_lock(&nira_global_rng_mutex);
}

void nira_random_platform_unlock(void) {
	pthread_mutex_unlock(&nira_global_rng_mutex);
}
