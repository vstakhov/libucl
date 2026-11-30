#include <stdint.h>
#include <stdlib.h>
#include "ucl.h"

/*
 * Round-trip harness for the serialise direction of libucl.
 *
 * Threat model: libucl is embedded as a configuration/deserialisation library
 * and re-serialises attacker-influencable structures (config files, JSON/YAML
 * endpoints and binary msgpack/cbor encodings). The emitter side
 * (ucl_emitter.c, ucl_emitter_utils.c, ucl_emitter_streamline.c) had no
 * OSS-Fuzz coverage at all before this harness: both pre-existing targets
 * parse and immediately free the parsed object without ever emitting it.
 *
 * The harness parses untrusted text with the UCL parser (a JSON superset)
 * and, when parsing succeeds, drives every emitter libucl ships: the six
 * ucl_object_emit_len formats, the generic ucl_object_emit_full path and the
 * incremental streamline emitter over the top-level structure.
 *
 * Parser limits are set explicitly: the library documents that processors of
 * untrusted data should opt into them via ucl_parser_set_limits(). This
 * bounds amplification (depth/nodes/allocations) so the harness does not
 * generate resource faults from pathological inputs.
 */

#define FUZZ_MAX_DEPTH 64
#define FUZZ_MAX_NODES (1u << 20)
#define FUZZ_MAX_ALLOC (64u << 20)

static void
set_fuzz_limits(struct ucl_parser *parser)
{
	struct ucl_parser_limits limits = {
		.max_depth = FUZZ_MAX_DEPTH,
		.max_nodes = FUZZ_MAX_NODES,
		.max_alloc = FUZZ_MAX_ALLOC,
	};

	ucl_parser_set_limits(parser, &limits);
}

static void
emit_all_formats(const ucl_object_t *obj)
{
	size_t len;

	for (int emit_type = UCL_EMIT_JSON; emit_type < UCL_EMIT_MAX; emit_type++) {
		unsigned char *out = ucl_object_emit_len(obj, emit_type, &len);

		if (out != NULL) {
			free(out);
		}
	}
}

static void
emit_full_memory(const ucl_object_t *obj)
{
	void *mem = NULL;
	struct ucl_emitter_functions *funcs;

	funcs = ucl_object_emit_memory_funcs(&mem);

	if (funcs == NULL) {
		return;
	}

	ucl_object_emit_full(obj, UCL_EMIT_JSON, funcs, NULL);
	ucl_object_emit_funcs_free(funcs);
	free(mem);
}

static void
emit_streamline_top(const ucl_object_t *obj)
{
	void *mem = NULL;
	struct ucl_emitter_functions *funcs;
	struct ucl_emitter_context *ctx;
	ucl_object_iter_t it = NULL;
	const ucl_object_t *cur;

	funcs = ucl_object_emit_memory_funcs(&mem);

	if (funcs == NULL) {
		return;
	}

	ctx = ucl_object_emit_streamline_new(obj, UCL_EMIT_CONFIG, funcs);

	if (ctx != NULL) {
		while ((cur = ucl_object_iterate(obj, &it, true)) != NULL) {
			ucl_type_t type = ucl_object_type(cur);

			if (type == UCL_OBJECT || type == UCL_ARRAY) {
				ucl_object_iter_t inner = NULL;
				const ucl_object_t *child;

				ucl_object_emit_streamline_start_container(ctx, cur);

				while ((child = ucl_object_iterate(cur, &inner, true)) != NULL) {
					ucl_object_emit_streamline_add_object(ctx, child);
				}

				ucl_object_emit_streamline_end_container(ctx);
			}
			else {
				ucl_object_emit_streamline_add_object(ctx, cur);
			}
		}

		ucl_object_emit_streamline_finish(ctx);
	}

	ucl_object_emit_funcs_free(funcs);
	free(mem);
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	struct ucl_parser *parser;
	ucl_object_t *obj;

	if (size == 0) {
		return 0;
	}

	parser = ucl_parser_new(UCL_PARSER_NO_TIME);

	if (parser == NULL) {
		return 0;
	}

	set_fuzz_limits(parser);

	if (ucl_parser_add_chunk_full(parser, data, size, 0,
			UCL_DUPLICATE_APPEND, UCL_PARSE_UCL)) {
		obj = ucl_parser_get_object(parser);

		if (obj != NULL) {
			emit_all_formats(obj);
			emit_full_memory(obj);
			emit_streamline_top(obj);
			ucl_object_unref(obj);
		}
	}

	ucl_parser_free(parser);

	return 0;
}
