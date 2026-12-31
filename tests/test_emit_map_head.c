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
 * DISCLAIMED. IN NO EVENT SHALL AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Regression test for the msgpack and cbor map head.
 *
 * A repeated key parses into one key holding several values. Both emitters
 * write only the first value of such a key, so the map head must count keys,
 * not values; counting values made the head claim more pairs than followed
 * and the document could not be parsed back.
 */

#include "ucl.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *input = "{\"a\": 1; \"a\": 2; \"b\": 3}";

/* number of distinct keys, which is what a binary map head has to carry */
static size_t
count_keys(const ucl_object_t *obj)
{
	ucl_object_iter_t it = NULL;
	size_t n = 0;

	while (ucl_object_iterate((ucl_object_t *)obj, &it, true) != NULL) {
		n++;
	}

	return n;
}

static void
check_format(enum ucl_emitter emit, enum ucl_parse_type parse, uint8_t head,
	const char *name)
{
	struct ucl_parser *parser;
	struct ucl_parser *reparser;
	ucl_object_t *obj, *back;
	unsigned char *out;
	size_t len = 0;

	parser = ucl_parser_new(0);
	assert(ucl_parser_add_chunk(parser, (const unsigned char *)input,
		strlen(input)));
	obj = ucl_parser_get_object(parser);
	assert(obj != NULL);
	assert(count_keys(obj) == 2);
	assert(obj->len == 3);

	out = ucl_object_emit_len(obj, emit, &len);
	assert(out != NULL);
	assert(len > 0);
	if (out[0] != head) {
		fprintf(stderr, "%s: map head is 0x%02x, expected 0x%02x\n", name,
			out[0], head);
		abort();
	}

	reparser = ucl_parser_new(0);
	if (!ucl_parser_add_chunk_full(reparser, out, len, 0,
			UCL_DUPLICATE_APPEND, parse)) {
		fprintf(stderr, "%s: emitted document does not parse: %s\n", name,
			ucl_parser_get_error(reparser));
		abort();
	}
	back = ucl_parser_get_object(reparser);
	assert(back != NULL);
	/* the repeated key contributes its first value only */
	assert(count_keys(back) == 2);
	assert(ucl_object_find_key(back, "a") != NULL);
	assert(ucl_object_find_key(back, "b") != NULL);
	assert(ucl_object_toint(ucl_object_find_key(back, "a")) == 1);

	ucl_object_unref(back);
	ucl_parser_free(reparser);
	free(out);
	ucl_object_unref(obj);
	ucl_parser_free(parser);

	printf("%s: ok\n", name);
}

int
main(void)
{
	/* 0x82 is a two-pair map head; counting values gave 0x83 and 0xa3 */
	check_format(UCL_EMIT_MSGPACK, UCL_PARSE_MSGPACK, 0x82, "msgpack");
	check_format(UCL_EMIT_CBOR, UCL_PARSE_CBOR, 0xa2, "cbor");

	return 0;
}
