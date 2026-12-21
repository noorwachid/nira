#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/random.h>
#endif

static inline uint64_t nira_rotl(uint64_t x, int k) {
	return (x << k) | (x >> (64 - k));
}

static uint64_t nira_splitmix64(uint64_t *x) {
	uint64_t z = (*x += 0x9E3779B97F4A7C15ULL);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
	return z ^ (z >> 31);
}

static int nira_read_os_entropy(uint8_t *buf, size_t len) {
#if defined(__linux__)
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
#endif
	int fd = open("/dev/urandom", O_RDONLY);
	if (fd >= 0) {
		size_t off = 0;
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

static void nira_state_seed_u64(uint64_t s[4], uint64_t seed) {
	uint64_t sm = seed;
	s[0] = nira_splitmix64(&sm);
	s[1] = nira_splitmix64(&sm);
	s[2] = nira_splitmix64(&sm);
	s[3] = nira_splitmix64(&sm);
	if ((s[0] | s[1] | s[2] | s[3]) == 0ULL) {
		s[0] = 0x9E3779B97F4A7C15ULL;
	}
}

static void nira_state_seed_entropy(uint64_t s[4]) {
	if (nira_read_os_entropy((uint8_t *)s, 32) == 0) {
		if ((s[0] | s[1] | s[2] | s[3]) != 0ULL) {
			return;
		}
	}
	struct timespec ts;
	uint64_t fallback = (uint64_t)(uintptr_t)s ^ ((uint64_t)getpid() << 32);
	if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
		fallback ^= ((uint64_t)ts.tv_sec * 1000000000ULL) ^ (uint64_t)ts.tv_nsec;
	}
	nira_state_seed_u64(s, fallback);
}

static uint64_t nira_state_next_u64(uint64_t s[4]) {
	uint64_t result = nira_rotl(s[1] * 5ULL, 7) * 9ULL;
	uint64_t t = s[1] << 17;

	s[2] ^= s[0];
	s[3] ^= s[1];
	s[1] ^= s[2];
	s[0] ^= s[3];

	s[2] ^= t;
	s[3] = nira_rotl(s[3], 45);

	return result;
}

static uint64_t nira_state_between_u64(uint64_t s[4], uint64_t bound) {
	if (bound <= 1ULL) {
		return 0ULL;
	}
	uint64_t threshold = (0ULL - bound) % bound;
	for (;;) {
		uint64_t r = nira_state_next_u64(s);
		if (r >= threshold) {
			return r % bound;
		}
	}
}

static void nira_state_next_bytes(uint64_t s[4], uint8_t *out, int64_t len) {
	if (out == NULL || len <= 0) {
		return;
	}
	int64_t i = 0;
	while (i + 8 <= len) {
		uint64_t v = nira_state_next_u64(s);
		memcpy(out + i, &v, 8);
		i += 8;
	}
	if (i < len) {
		uint64_t v = nira_state_next_u64(s);
		memcpy(out + i, &v, (size_t)(len - i));
	}
}

void nira_random_seed(uint8_t *state32, uint64_t seed) {
	if (state32 == NULL) {
		return;
	}
	uint64_t s[4];
	nira_state_seed_u64(s, seed);
	memcpy(state32, s, 32);
}

void nira_random_seed_entropy(uint8_t *state32) {
	if (state32 == NULL) {
		return;
	}
	uint64_t s[4];
	nira_state_seed_entropy(s);
	memcpy(state32, s, 32);
}

uint64_t nira_random_next_u64(uint8_t *state32) {
	if (state32 == NULL) {
		return 0ULL;
	}
	uint64_t s[4];
	memcpy(s, state32, 32);
	uint64_t out = nira_state_next_u64(s);
	memcpy(state32, s, 32);
	return out;
}

uint64_t nira_random_between_u64(uint8_t *state32, uint64_t bound) {
	if (state32 == NULL) {
		return 0ULL;
	}
	uint64_t s[4];
	memcpy(s, state32, 32);
	uint64_t out = nira_state_between_u64(s, bound);
	memcpy(state32, s, 32);
	return out;
}

void nira_random_next_bytes(uint8_t *state32, uint8_t *out, int64_t len) {
	if (state32 == NULL || out == NULL || len <= 0) {
		return;
	}
	uint64_t s[4];
	memcpy(s, state32, 32);
	nira_state_next_bytes(s, out, len);
	memcpy(state32, s, 32);
}

/* Global shared thread-safe RNG */
static pthread_mutex_t nira_global_rng_mutex = PTHREAD_MUTEX_INITIALIZER;
static int nira_global_rng_initialized = 0;
static uint64_t nira_global_rng_state[4];

static void nira_global_ensure_init_locked(void) {
	if (!nira_global_rng_initialized) {
		nira_state_seed_entropy(nira_global_rng_state);
		nira_global_rng_initialized = 1;
	}
}

void nira_random_global_seed(uint64_t seed) {
	pthread_mutex_lock(&nira_global_rng_mutex);
	nira_state_seed_u64(nira_global_rng_state, seed);
	nira_global_rng_initialized = 1;
	pthread_mutex_unlock(&nira_global_rng_mutex);
}

uint64_t nira_random_global_next_u64(void) {
	pthread_mutex_lock(&nira_global_rng_mutex);
	nira_global_ensure_init_locked();
	uint64_t out = nira_state_next_u64(nira_global_rng_state);
	pthread_mutex_unlock(&nira_global_rng_mutex);
	return out;
}

uint64_t nira_random_global_between_u64(uint64_t bound) {
	pthread_mutex_lock(&nira_global_rng_mutex);
	nira_global_ensure_init_locked();
	uint64_t out = nira_state_between_u64(nira_global_rng_state, bound);
	pthread_mutex_unlock(&nira_global_rng_mutex);
	return out;
}

void nira_random_global_next_bytes(uint8_t *out, int64_t len) {
	if (out == NULL || len <= 0) {
		return;
	}
	pthread_mutex_lock(&nira_global_rng_mutex);
	nira_global_ensure_init_locked();
	nira_state_next_bytes(nira_global_rng_state, out, len);
	pthread_mutex_unlock(&nira_global_rng_mutex);
}
