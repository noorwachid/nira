#include <stddef.h>
#include <stdint.h>
#include <string.h>

int nira_random_platform_entropy(uint8_t *buf, size_t len);
uint64_t nira_random_platform_fallback_seed(const void *ptr);
void nira_random_platform_lock(void);
void nira_random_platform_unlock(void);

static inline uint64_t nira_rotl(uint64_t x, int k) {
	return (x << k) | (x >> (64 - k));
}

static uint64_t nira_splitmix64(uint64_t *x) {
	uint64_t z = (*x += 0x9E3779B97F4A7C15ULL);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
	return z ^ (z >> 31);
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
	if (nira_random_platform_entropy((uint8_t *)s, 32) == 0) {
		if ((s[0] | s[1] | s[2] | s[3]) != 0ULL) {
			return;
		}
	}
	nira_state_seed_u64(s, nira_random_platform_fallback_seed(s));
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
static int nira_global_rng_initialized = 0;
static uint64_t nira_global_rng_state[4];

static void nira_global_ensure_init_locked(void) {
	if (!nira_global_rng_initialized) {
		nira_state_seed_entropy(nira_global_rng_state);
		nira_global_rng_initialized = 1;
	}
}

void nira_random_global_seed(uint64_t seed) {
	nira_random_platform_lock();
	nira_state_seed_u64(nira_global_rng_state, seed);
	nira_global_rng_initialized = 1;
	nira_random_platform_unlock();
}

uint64_t nira_random_global_next_u64(void) {
	nira_random_platform_lock();
	nira_global_ensure_init_locked();
	uint64_t out = nira_state_next_u64(nira_global_rng_state);
	nira_random_platform_unlock();
	return out;
}

uint64_t nira_random_global_between_u64(uint64_t bound) {
	nira_random_platform_lock();
	nira_global_ensure_init_locked();
	uint64_t out = nira_state_between_u64(nira_global_rng_state, bound);
	nira_random_platform_unlock();
	return out;
}

void nira_random_global_next_bytes(uint8_t *out, int64_t len) {
	if (out == NULL || len <= 0) {
		return;
	}
	nira_random_platform_lock();
	nira_global_ensure_init_locked();
	nira_state_next_bytes(nira_global_rng_state, out, len);
	nira_random_platform_unlock();
}
