#!/usr/bin/env python3
#
# Seed corpus generator for ucl_api_fuzzer.
#
# Harness input layout: four selector bytes (parser flags, duplicate
# strategy, parse type, priority+chunk count) followed by the document area.
# This script wraps upstream's own UCL text fixtures (tests/basic/*.in) in
# several flag combinations, adds canonical S-expression seeds on the CSEXP
# parse type, and multi-chunk variants (the harness splits the document area
# into 2..4 chunks, reaching the stateful accumulation and incremental
# insertion paths).
#
# Usage: ucl_api_seed_corpus.py <tests/basic-dir> <output-dir>

import glob
import os
import sys

# Well-formed canonical S-expressions (upstream test format: (len:atom)).
CSEXP_SEEDS = (
	b'((3:abc)(4:test))',
	b'(3:abc)',
	b'(1:1)',
	b'((1:a)(1:b)(1:c))',
	b'((2:ab)(3:cd(e)f))',
)

# (flags, dup, parse_type, prio_nibbles) headers used for the UCL fixtures.
# flags: 0 default, 4 NO_IMPLICIT_ARRAYS, 8 SAVE_COMMENTS,
#        16 DISABLE_MACRO, 3 KEY_LOWERCASE|NO_TIME, 6 NO_TIME|NO_IMPLICIT_ARRAYS
UCL_HEADERS = (
	bytes([0, 0, 0, 0]),      # defaults, 2 chunks
	bytes([4, 0, 0, 0]),      # explicit arrays, 2 chunks
	bytes([8, 0, 0, 0]),      # save comments, 2 chunks
	bytes([16, 1, 0, 0]),     # macros disabled, merge, 2 chunks
	bytes([3, 2, 0, 0x10]),   # lowercase+no-time, rewrite, 3 chunks
	bytes([6, 3, 3, 0x20]),   # no-time+explicit-arrays, error-dup, AUTO, 4 chunks
)


def main(argv):
	if len(argv) != 3:
		sys.stderr.write('usage: ucl_api_seed_corpus.py <basic-dir> <output-dir>\n')
		return 2

	src_dir, out_dir = argv[1], argv[2]
	os.makedirs(out_dir, exist_ok=True)

	count = 0
	for path in sorted(glob.glob(os.path.join(src_dir, '*.in'))):
		with open(path, 'rb') as f:
			doc = f.read()
		if not doc or len(doc) > 8192:
			continue
		for header in UCL_HEADERS:
			with open(os.path.join(out_dir, 'seed_%04d.ucl' % count), 'wb') as f:
				f.write(header + doc)
			count += 1

	for doc in CSEXP_SEEDS:
		# parse type byte 2 -> UCL_PARSE_CSEXP
		with open(os.path.join(out_dir, 'seed_%04d.ucl' % count), 'wb') as f:
			f.write(bytes([0, 0, 2, 0]) + doc)
		count += 1

	if count == 0:
		sys.stderr.write('error: no usable fixtures in %s\n' % src_dir)
		return 1

	print('ucl_api_seed_corpus: wrote %d seeds' % count)
	return 0


if __name__ == '__main__':
	sys.exit(main(sys.argv))
