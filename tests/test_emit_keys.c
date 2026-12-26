/*
 * Keys that arrive without UCL_OBJECT_NEED_KEY_ESCAPE (msgpack, cbor) must not
 * change the structure of emitted config and yaml.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "ucl.h"

/* Parse {key: value} from msgpack; value is 1, {"n": 1} or [1] */
static ucl_object_t *
from_msgpack(const unsigned char *key, size_t len, int kind)
{
	unsigned char in[600];
	size_t n = 0;
	struct ucl_parser *p;
	ucl_object_t *obj;

	assert(len > 0 && len < 256);
	in[n++] = 0x81;
	in[n++] = 0xd9;
	in[n++] = (unsigned char) len;
	memcpy(in + n, key, len);
	n += len;
	if (kind == 1) {
		memcpy(in + n, "\x81\xa1n\x01", 4);
		n += 4;
	}
	else if (kind == 2) {
		memcpy(in + n, "\x91\x01", 2);
		n += 2;
	}
	else {
		in[n++] = 0x01;
	}

	p = ucl_parser_new(0);
	assert(ucl_parser_add_chunk_full(p, in, n, 0, UCL_DUPLICATE_APPEND,
									 UCL_PARSE_MSGPACK));
	obj = ucl_parser_get_object(p);
	ucl_parser_free(p);
	assert(obj != NULL);

	return obj;
}

/* Control characters the string writer cannot spell become U+FFFD */
static int
is_lossy(unsigned char c)
{
	return (c < 0x20 && strchr("\n\r\b\t\f\v", c) == NULL) || c == 0 || c == 0x7f;
}

static void
check_output(const ucl_object_t *obj, enum ucl_emitter type,
			 const unsigned char *key, size_t len, int kind)
{
	unsigned char *out = ucl_object_emit(obj, type);
	struct ucl_parser *p = ucl_parser_new(UCL_PARSER_NO_TIME);
	ucl_object_t *back;
	const ucl_object_t *cur;
	ucl_object_iter_t it = NULL;
	size_t i, keylen;
	const char *got;
	int lossy = 0;

	assert(out != NULL);
	if (!ucl_parser_add_string(p, (const char *) out, 0)) {
		fprintf(stderr, "kind %d, unreadable output:\n%s\n%s\n", kind, out,
				ucl_parser_get_error(p));
		abort();
	}
	back = ucl_parser_get_object(p);
	assert(back != NULL);

	cur = ucl_object_iterate(back, &it, true);
	assert(cur != NULL);
	got = ucl_object_keyl(cur, &keylen);
	for (i = 0; i < len; i++) {
		lossy |= is_lossy(key[i]);
	}
	if (!lossy && (keylen != len || memcmp(got, key, len) != 0)) {
		fprintf(stderr, "key changed, output was:\n%s\n", out);
		abort();
	}
	assert(ucl_object_type(cur) ==
		   (kind == 1 ? UCL_OBJECT : kind == 2 ? UCL_ARRAY : UCL_INT));
	if (ucl_object_iterate(back, &it, true) != NULL) {
		fprintf(stderr, "a key was added, output was:\n%s\n", out);
		abort();
	}

	ucl_object_unref(back);
	ucl_parser_free(p);
	free(out);
}

static void
check(const void *key, size_t len)
{
	int kind;

	for (kind = 0; kind < 3; kind++) {
		ucl_object_t *obj = from_msgpack(key, len, kind);

		check_output(obj, UCL_EMIT_CONFIG, key, len, kind);
		check_output(obj, UCL_EMIT_YAML, key, len, kind);
		ucl_object_unref(obj);
	}
}

int main(void)
{
	static const char *const cases[] = {
		"a = 1\nadmin", "a: 1\nadmin", "a;admin", "a,admin", "a {admin", "a}",
		"a [", "a#b", "#a", "/*a", "a/*b*/", "//a", "/a/b", ".include", ".a",
		"-a", "+a", "1", "1a", "a.b", "a-b", "a_b", "_", "a b", " a", "a ",
		"\"", "\"a\"", "a\"b", "'", "a\\", "a\\\"b", "a$b", "${ABI}", "<<EOD",
		"null", "true", "{", "}", "[", "]", "=", ":", ";", ",", "caf\xc3\xa9",
		"\xf0\x9f\x98\x80"};
	/* Characters that mean something to the parser, plus ordinary ones */
	static const char alphabet[] = "a1_-./*#=:;,{}[]<>\"'\\$ \n\r\t+";
	unsigned char key[255];
	unsigned long seed = 1;
	size_t i, j, len;
	int c;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		check(cases[i], strlen(cases[i]));
	}

	/* Every byte value alone, leading, inner and trailing */
	for (c = 0; c < 256; c++) {
		key[0] = c;
		check(key, 1);
		memcpy(key, "?b", 2);
		key[0] = c;
		check(key, 2);
		memcpy(key, "a?b", 3);
		key[1] = c;
		check(key, 3);
		memcpy(key, "a?", 2);
		key[1] = c;
		check(key, 2);
	}

	/* Longest key a str8 carries */
	memset(key, 'k', sizeof(key));
	check(key, sizeof(key));
	key[200] = '\n';
	check(key, sizeof(key));

	for (i = 0; i < 20000; i++) {
		seed = seed * 1103515245 + 12345;
		len = 1 + (seed >> 16) % 12;
		for (j = 0; j < len; j++) {
			seed = seed * 1103515245 + 12345;
			key[j] = alphabet[(seed >> 16) % (sizeof(alphabet) - 1)];
		}
		check(key, len);
	}

	return 0;
}
