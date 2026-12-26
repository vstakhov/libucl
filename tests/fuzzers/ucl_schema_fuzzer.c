#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ucl.h"

/*
 * Harness for the JSON-schema-v4 validation engine (ucl_schema.c).
 *
 * Before this harness the module was compiled into libucl.a but referenced by
 * no OSS-Fuzz target, so the linker dropped it and none of its 1284 lines of
 * untrusted-input-driven logic was ever fuzzed.
 *
 * Threat model: schemas are frequently external and untrusted (fetched
 * config validation, embedded validators). The validator walks two attacker
 * controlled documents with string comparisons, numeric/pattern constraints,
 * dependency resolution, reference lookup and recursion; a real bug here is
 * memory unsafety or unbounded recursion reachable from configuration data.
 *
 * Input layout (self-delimiting, no escaping needed):
 *   data[0..1]  schema length, little-endian (clamped to the document area)
 *   data[2..3]  instance length, little-endian (clamped to the remainder)
 *   data[4..]   three concatenated UCL/JSON documents: schema | instance | ext
 * The UCL parser accepts plain JSON too, so seeds and mutations can use both
 * notations. Validation runs through all three public entry points. The
 * ext document, when it parses, exercises the external-reference lookup path
 * (ucl_object_validate_root_ext may modify ext_refs, which is why it gets an
 * independently owned object).
 *
 * Parser limits are set explicitly for every document: the library documents
 * that processors of untrusted data should opt in via ucl_parser_set_limits();
 * the depth bound also bounds validator recursion.
 */

#define FUZZ_MAX_DEPTH 64
#define FUZZ_MAX_NODES (1u << 20)
#define FUZZ_MAX_ALLOC (64u << 20)

static ucl_object_t *
parse_doc(const unsigned char *data, size_t len)
{
	struct ucl_parser *parser;
	struct ucl_parser_limits limits = {
		.max_depth = FUZZ_MAX_DEPTH,
		.max_nodes = FUZZ_MAX_NODES,
		.max_alloc = FUZZ_MAX_ALLOC,
	};
	ucl_object_t *obj;

	parser = ucl_parser_new(UCL_PARSER_NO_TIME);

	if (parser == NULL) {
		return NULL;
	}

	ucl_parser_set_limits(parser, &limits);

	if (!ucl_parser_add_chunk_full(parser, data, len, 0,
			UCL_DUPLICATE_APPEND, UCL_PARSE_UCL)) {
		ucl_parser_free(parser);

		return NULL;
	}

	obj = ucl_parser_get_object(parser);
	ucl_parser_free(parser);

	return obj;
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	const unsigned char *docs, *schema_data, *inst_data, *ext_data;
	size_t dlen, s1, s2, schema_len, inst_len, ext_len;
	ucl_object_t *schema, *inst, *ext;
	struct ucl_schema_error err;

	if (size < 8) {
		return 0;
	}

	s1 = (size_t) data[0] | ((size_t) data[1] << 8);
	s2 = (size_t) data[2] | ((size_t) data[3] << 8);

	docs = data + 4;
	dlen = size - 4;

	if (s1 > dlen) {
		s1 = dlen;
	}

	if (s2 > dlen - s1) {
		s2 = dlen - s1;
	}

	schema_data = docs;
	schema_len = s1;
	inst_data = docs + s1;
	inst_len = s2;
	ext_data = docs + s1 + s2;
	ext_len = dlen - s1 - s2;

	schema = parse_doc(schema_data, schema_len);

	if (schema == NULL) {
		return 0;
	}

	inst = parse_doc(inst_data, inst_len);
	ext = parse_doc(ext_data, ext_len);

	memset(&err, 0, sizeof(err));

	if (inst != NULL) {
		(void) ucl_object_validate(schema, inst, &err);
		(void) ucl_object_validate_root(schema, inst, schema, &err);
		(void) ucl_object_validate_root_ext(schema, inst, schema, ext, &err);
		ucl_object_unref(inst);
	}

	if (ext != NULL) {
		ucl_object_unref(ext);
	}

	ucl_object_unref(schema);

	return 0;
}
