																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																																															#!/usr/bin/env python3
#
# Seed corpus generator for ucl_schema_fuzzer.
#
# The harness input layout is: two little-endian 16-bit lengths (schema,
# instance) followed by three concatenated UCL/JSON documents (schema |
# instance | ext-refs). This script extracts the real schema/data pairs from
# upstream's JSON-Schema-Test-Suite fixtures (tests/schema/*.json: each file
# holds an array of {description, data, schema, valid} test cases) and lays
# each pair out in the harness input format, so validation actually walks the
# schema tree instead of bouncing off a type check on the wrapper array.
# Fixtures that are not test-case lists (or entries without a schema) fall
# back to whole-file-as-schema against a small instance.
#
# Usage: ucl_schema_seed_corpus.py <tests/schema-dir> <output-dir>

import glob
import json
import os
import struct
import sys

EXT = b'{"ext": true}'
FALLBACK_INSTANCES = (
	b'{"a": 1}',
	b'{"items": [1, 2, 3], "s": "x"}',
	b'{}',
	b'[1, 2, 3]',
	b'"scalar"',
)


def compact(obj):
	return json.dumps(obj, separators=(',', ':')).encode()


def emit(out_dir, count, schema, inst):
	docs = schema + inst + EXT
	raw = struct.pack('<HH', len(schema), len(inst)) + docs
	with open(os.path.join(out_dir, 'seed_%04d.schema' % count), 'wb') as f:
		f.write(raw)
	return count + 1


def main(argv):
	if len(argv) != 3:
		sys.stderr.write('usage: ucl_schema_seed_corpus.py <schema-dir> <output-dir>\n')
		return 2

	src_dir, out_dir = argv[1], argv[2]
	os.makedirs(out_dir, exist_ok=True)

	count = 0
	for path in sorted(glob.glob(os.path.join(src_dir, '*.json'))):
		with open(path, 'rb') as f:
			raw_file = f.read()
		try:
			doc = json.loads(raw_file)
		except (ValueError, UnicodeDecodeError):
			continue

		if isinstance(doc, list):
			# JSON-Schema-Test-Suite layout: array of test cases.
			for entry in doc:
				if not isinstance(entry, dict):
					continue
				schema = entry.get('schema')
				if not isinstance(schema, (dict, list, bool)):
					continue
				try:
					schema_b = compact(schema)
				except (TypeError, ValueError):
					continue
				if len(schema_b) > 65535:
					continue
				data = entry.get('data')
				inst_b = compact(data) if data is not None else b'{}'
				if len(inst_b) > 65535:
					inst_b = b'{}'
				count = emit(out_dir, count, schema_b, inst_b)
		else:
			# Not a test-case list: whole document as the schema.
			schema_b = raw_file.strip()
			if not schema_b or len(schema_b) > 65535:
				continue
			for inst in FALLBACK_INSTANCES:
				count = emit(out_dir, count, schema_b, inst)

	if count == 0:
		sys.stderr.write('error: no usable schema fixtures in %s\n' % src_dir)
		return 1

	print('ucl_schema_seed_corpus: wrote %d seeds' % count)
	return 0


if __name__ == '__main__':
	sys.exit(main(sys.argv))
