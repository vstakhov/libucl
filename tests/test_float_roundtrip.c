/* Copyright (c) 2026, Vsevolod Stakhov
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *       * Redistributions of source code must retain the above copyright
 *         notice, this list of conditions and the following disclaimer.
 *       * Redistributions in binary form must reproduce the above copyright
 *         notice, this list of conditions and the following disclaimer in the
 *         documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED ''AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Doubles must come back as the same double after being emitted and read
 * again. The emitter prints six decimal places by default, which is fine for
 * values that fit in six decimals and wrong for everything else, so this walks
 * a table of values that do not fit and checks the round trip.
 */

#include "ucl.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

struct float_case {
	double value;
	const char *what;
	int via_parser; /* 0 when the parser does not give the value back as a float */
};

static const struct float_case cases[] = {
	{1e-7, "1e-7", 1},
	{5e-7, "5e-7", 1},
	{9.999999e-7, "just under 1e-6", 1},
	{1.0 / 3.0, "one third", 1},
	{0.99999999, "just under one", 1},
	{0.1, "one tenth", 1},
	{0.01, "one hundredth", 1},
	{123.2, "123.2", 1},
	{3.14159265358979, "pi", 1},
	{2.718281828459045, "e", 1},
	{1.5, "1.5", 1},
	{-1.5, "-1.5", 1},
	{0.0, "zero", 1},
	{-0.0, "negative zero", 1},
	{2.0, "integral double", 1},
	{-8.551274266649144e-07, "small negative", 1},
	{268622.1661748289, "large fraction", 1},
	{0.30000000000000004, "0.1 + 0.2", 1},
	{1e-300, "1e-300", 1},
	{1e-200, "1e-200", 1},
	{1e-100, "1e-100", 1},
	{1e100, "1e100", 1},
	{1e119, "1e119", 1},
	{123456789.12345678, "mixed", 1},
	{2147483647.0, "int max as a double", 1},
	{-2147483648.0, "int min as a double", 1},
	{9007199254740992.0, "2^53", 1},
	{2.2250738585072014e-308, "DBL_MIN", 1},
	{1e300, "1e300", 0},
	{1.7976931348623157e308, "DBL_MAX", 0},
	{5e-324, "smallest subnormal", 0},
	{1e-320, "subnormal", 0},
};

int
main(void)
{
	ucl_object_t *top, *obj, *parsed;
	struct ucl_parser *parser;
	const ucl_object_t *found;
	unsigned char *out;
	double back;
	size_t i, failed = 0;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i ++) {
		top = ucl_object_typed_new(UCL_OBJECT);
		obj = ucl_object_fromdouble(cases[i].value);
		ucl_object_insert_key(top, obj, "v", 1, false);
		out = ucl_object_emit(top, UCL_EMIT_JSON);

		if (out == NULL) {
			printf("not emitted: %s\n", cases[i].what);
			failed ++;
			ucl_object_unref(top);
			continue;
		}

		if (!cases[i].via_parser) {
			/* the parser refuses these, so the value has to survive strtod */
			back = strtod((const char *)out + strcspn((const char *)out, "-0123456789"),
				NULL);
			if (memcmp(&back, &cases[i].value, sizeof(back)) != 0) {
				printf("changed: %s -> %s\n", cases[i].what, out);
				failed ++;
			}
			free(out);
			ucl_object_unref(top);
			continue;
		}

		parser = ucl_parser_new(0);
		if (!ucl_parser_add_chunk(parser, out, strlen((const char *)out))) {
			printf("not parsed: %s -> %s\n", cases[i].what, out);
			failed ++;
			ucl_parser_free(parser);
			free(out);
			ucl_object_unref(top);
			continue;
		}

		parsed = ucl_parser_get_object(parser);
		found = ucl_object_lookup(parsed, "v");

		if (found == NULL || ucl_object_type(found) != UCL_FLOAT) {
			printf("lost the float type: %s -> %s\n", cases[i].what, out);
			failed ++;
		}
		else {
			back = ucl_object_todouble(found);

			if (memcmp(&back, &cases[i].value, sizeof(back)) != 0) {
				printf("changed: %s -> %s (%.17g)\n", cases[i].what, out, back);
				failed ++;
			}
		}

		ucl_object_unref(parsed);
		ucl_parser_free(parser);
		free(out);
		ucl_object_unref(top);
	}

	if (failed > 0) {
		printf("%zu of %zu values did not survive\n", failed,
			sizeof(cases) / sizeof(cases[0]));
		return 1;
	}

	return 0;
}
