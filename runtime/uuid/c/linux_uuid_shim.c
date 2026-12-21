#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t nira_uuid_v7_mutex = PTHREAD_MUTEX_INITIALIZER;
static int64_t nira_uuid_v7_last_ms = -1;
static uint16_t nira_uuid_v7_last_seq = 0;

static int nira_uuid_read_urandom(uint8_t *buf, size_t len) {
	int fd = open("/dev/urandom", O_RDONLY);
	if (fd < 0) {
		return -1;
	}
	size_t off = 0;
	while (off < len) {
		ssize_t n = read(fd, buf + off, len - off);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			close(fd);
			return -1;
		}
		if (n == 0) {
			close(fd);
			return -1;
		}
		off += (size_t)n;
	}
	close(fd);
	return 0;
}

int32_t nira_uuid_random_bytes(uint8_t *buf, int64_t len) {
	if (buf == NULL || len < 0) {
		return -1;
	}
	if (len == 0) {
		return 0;
	}
	size_t total = (size_t)len;
	size_t off = 0;
	while (off < total) {
		ssize_t n = getrandom(buf + off, total - off, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			if (errno == ENOSYS) {
				return nira_uuid_read_urandom(buf + off, total - off);
			}
			return -1;
		}
		off += (size_t)n;
	}
	return 0;
}

int64_t nira_uuid_now_ms(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
		return 0;
	}
	return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

int32_t nira_uuid_generate_v7(uint8_t *out16) {
	if (out16 == NULL) {
		return -1;
	}
	if (nira_uuid_random_bytes(out16, 16) != 0) {
		return -1;
	}

	int64_t now_ms = nira_uuid_now_ms();
	if (now_ms < 0) {
		now_ms = 0;
	}

	pthread_mutex_lock(&nira_uuid_v7_mutex);
	if (now_ms > nira_uuid_v7_last_ms) {
		nira_uuid_v7_last_ms = now_ms;
		nira_uuid_v7_last_seq = (uint16_t)(((out16[6] & 0x0F) << 8) | out16[7]);
	} else {
		nira_uuid_v7_last_seq = (uint16_t)((nira_uuid_v7_last_seq + 1) & 0x0FFF);
		if (nira_uuid_v7_last_seq == 0) {
			nira_uuid_v7_last_ms += 1;
		}
	}
	uint64_t ts = (uint64_t)nira_uuid_v7_last_ms;
	uint16_t seq = nira_uuid_v7_last_seq;
	pthread_mutex_unlock(&nira_uuid_v7_mutex);

	/* 48-bit Unix timestamp in milliseconds (big-endian) */
	out16[0] = (uint8_t)((ts >> 40) & 0xFF);
	out16[1] = (uint8_t)((ts >> 32) & 0xFF);
	out16[2] = (uint8_t)((ts >> 24) & 0xFF);
	out16[3] = (uint8_t)((ts >> 16) & 0xFF);
	out16[4] = (uint8_t)((ts >> 8) & 0xFF);
	out16[5] = (uint8_t)(ts & 0xFF);

	/* 4-bit version (7) + 12-bit monotonic rand_a */
	out16[6] = (uint8_t)(0x70 | ((seq >> 8) & 0x0F));
	out16[7] = (uint8_t)(seq & 0xFF);

	/* 2-bit RFC 9562 variant (10xx) + 62-bit rand_b */
	out16[8] = (uint8_t)((out16[8] & 0x3F) | 0x80);

	return 0;
}
