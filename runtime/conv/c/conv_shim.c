#include <stdint.h>
#include <stdlib.h>

int64_t nira_conv_parse_int(const char* s) {
	if (!s || !s[0]) return 0;
	return (int64_t)strtoll(s, NULL, 10);
}

double nira_conv_parse_float(const char* s) {
	if (!s || !s[0]) return 0.0;
	return strtod(s, NULL);
}