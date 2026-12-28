#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t nira_global_rng_mutex = PTHREAD_MUTEX_INITIALIZER;

int nira_random_platform_entropy(uint8_t *buf, size_t len) {
	if (!buf && len > 0) return -1;
	if (len > 0) {
		arc4random_buf(buf, len);
	}
	return 0;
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
