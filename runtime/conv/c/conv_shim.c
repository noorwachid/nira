#include <stdint.h>
#include <stdlib.h>

int64_t nira_conv_parse_int(uint8_t* s) {
	if (!s || !s[0]) return 0;
	return (int64_t)strtoll((const char*)s, NULL, 10);
}

double nira_conv_parse_float(uint8_t* s) {
	if (!s || !s[0]) return 0.0;
	return strtod((const char*)s, NULL);
}