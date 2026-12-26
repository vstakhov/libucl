/*
 * Regression test: .inherit must not copy an object into an object that
 * encloses it, and must not replace the values of an object by its own copy.
 *
 * The enclosing object holds the target, so every such inherit copied
 * everything the previous ones had copied and doubled the size of the tree:
 * a nesting of a few dozen levels, a few hundred bytes of input, exhausted
 * the memory. Inheriting from an object that does not enclose the target,
 * or the target itself without replacing, has to keep working.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ucl.h"

#define LEVELS 12

static int
check(const char *input, bool expect_ok, const char *what)
{
	struct ucl_parser *parser = ucl_parser_new(0);
	bool ok = ucl_parser_add_string(parser, input, strlen(input));
	int ret = EXIT_SUCCESS;

	if (ok != expect_ok) {
		fprintf(stderr, "%s: parsing %s, expected %s\n", what,
				ok ? "succeeded" : "failed", expect_ok ? "success" : "failure");
		ret = EXIT_FAILURE;
	}
	else if (!ok && strstr(ucl_parser_get_error(parser), "into itself") == NULL) {
		fprintf(stderr, "%s: unexpected error: %s\n", what,
				ucl_parser_get_error(parser));
		ret = EXIT_FAILURE;
	}
	ucl_parser_free(parser);

	return ret;
}

int
main(void)
{
	char nested[4096];
	size_t len;
	int i, ret = EXIT_SUCCESS;

	len = (size_t) snprintf(nested, sizeof(nested), "a { x = 1\n");
	for (i = 0; i < LEVELS; i++) {
		len += (size_t) snprintf(nested + len, sizeof(nested) - len,
								 "n%d { .inherit \"a\"\n", i);
	}
	for (i = 0; i <= LEVELS; i++) {
		len += (size_t) snprintf(nested + len, sizeof(nested) - len, "}\n");
	}

	ret |= check(nested, false, "nested inherit of an enclosing object");
	ret |= check("a { x = 1; .inherit \"a\" }", true, "inherit of itself");
	ret |= check("a { x = 1; .inherit(replace=true) \"a\" }", false,
				 "replacing by a copy of itself");
	ret |= check("a { b { .inherit \"a\" } }", false, "inherit of the parent");
	ret |= check("a { x = 1 } b { .inherit \"a\" }", true, "inherit of a sibling");
	ret |= check("a { x = 1 } b { c { .inherit \"a\" } }", true,
				 "inherit of a sibling from a nested object");
	ret |= check("a { x = 1 } a { y = 2; .inherit \"a\" }", true,
				 "inherit of the previous object of the same key");

	return ret;
}
