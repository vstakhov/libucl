/*
 * Extension values are ignored, but each one still counts as an element of the
 * array or map that holds it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "ucl.h"

static unsigned char buf[200000];
static size_t n;

static void put(int c) { buf[n++] = (unsigned char) c; }

/* Append one extension value of the given format with `len` bytes of data */
static void
ext(int fmt, size_t len)
{
	size_t i;

	put(fmt);
	if (fmt == 0xc7) {
		put(len);
	}
	else if (fmt == 0xc8) {
		put(len >> 8);
		put(len);
	}
	else if (fmt == 0xc9) {
		put(len >> 24);
		put(len >> 16);
		put(len >> 8);
		put(len);
	}
	put(1); /* extension type */
	for (i = 0; i < len; i++) {
		/* data that would read as msgpack if it were not skipped */
		put(0x91);
	}
}

static const struct {
	int fmt;
	size_t len;
} exts[] = {{0xd4, 1}, {0xd5, 2}, {0xd6, 4}, {0xd7, 8}, {0xd8, 16},
			{0xc7, 0}, {0xc7, 1}, {0xc7, 255}, {0xc8, 0}, {0xc8, 256},
			{0xc9, 0}, {0xc9, 70000}};
#define NEXTS (sizeof(exts) / sizeof(exts[0]))

static void
expect(const char *json)
{
	struct ucl_parser *p = ucl_parser_new(0);
	ucl_object_t *obj;
	unsigned char *out;
	size_t cut, step;

	if (!ucl_parser_add_chunk_full(p, buf, n, 0, UCL_DUPLICATE_APPEND,
								   UCL_PARSE_MSGPACK)) {
		fprintf(stderr, "expected %s, got error: %s\n", json,
				ucl_parser_get_error(p));
		abort();
	}
	obj = ucl_parser_get_object(p);
	assert(obj != NULL);
	out = ucl_object_emit(obj, UCL_EMIT_JSON_COMPACT);
	if (strcmp((const char *) out, json) != 0) {
		fprintf(stderr, "expected %s, got %s\n", json, out);
		abort();
	}
	free(out);
	ucl_object_unref(obj);
	ucl_parser_free(p);

	/* No truncation of a valid message is valid */
	step = n > 1000 ? 997 : 1;
	for (cut = 1; cut < n; cut += step) {
		unsigned char *part = malloc(cut); /* exact size, for ASan */

		memcpy(part, buf, cut);
		p = ucl_parser_new(0);
		if (ucl_parser_add_chunk_full(p, part, cut, 0, UCL_DUPLICATE_APPEND,
									  UCL_PARSE_MSGPACK)) {
			fprintf(stderr, "%zu of %zu bytes accepted for %s\n", cut, n, json);
			abort();
		}
		ucl_parser_free(p);
		free(part);
	}
}

int main(void)
{
	size_t i;

	for (i = 0; i < NEXTS; i++) {
		int f = exts[i].fmt;
		size_t l = exts[i].len;

		/* arrays: only, first, middle, last, repeated */
		n = 0; put(0x91); ext(f, l); expect("[]");
		n = 0; put(0x92); ext(f, l); put(5); expect("[5]");
		n = 0; put(0x93); put(4); ext(f, l); put(5); expect("[4,5]");
		n = 0; put(0x92); put(5); ext(f, l); expect("[5]");
		n = 0; put(0x92); ext(f, l); ext(f, l); expect("[]");

		/* maps: the pair is dropped */
		n = 0; put(0x81); put(0xa1); put('a'); ext(f, l); expect("{}");
		n = 0; put(0x82); put(0xa1); put('a'); ext(f, l);
		put(0xa1); put('b'); put(2); expect("{\"b\":2}");
		n = 0; put(0x82); put(0xa1); put('b'); put(2);
		put(0xa1); put('a'); ext(f, l); expect("{\"b\":2}");

		/* nothing moves from the outer container into the inner one */
		n = 0; put(0x92); put(0x91); ext(f, l); put(0xa1); put('x');
		expect("[[],\"x\"]");
		n = 0; put(0x92); put(0x81); put(0xa1); put('a'); ext(f, l); put(7);
		expect("[{},7]");
		n = 0; put(0x82); put(0xa1); put('a'); put(0x91); ext(f, l);
		put(0xa1); put('b'); put(2); expect("{\"a\":[],\"b\":2}");

		/* ignored value closing several containers at once */
		n = 0; put(0x92); put(0x91); put(0x91); ext(f, l); put(3);
		expect("[[[]],3]");
	}

	return 0;
}
