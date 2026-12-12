/*
 * Regression test: an include in the arguments of a macro must count towards
 * the include nesting limit.
 *
 * The arguments are parsed by a parser of their own. When it restarted the
 * nesting count at zero, a file that includes itself from the arguments of a
 * macro recursed until the stack was exhausted instead of failing at the limit.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ucl.h"
#include "ucl_internal.h"

#undef NDEBUG
#include <assert.h>

static bool
check_args(const unsigned char *data, size_t len, const ucl_object_t *args,
		   void *ud)
{
	bool *called = ud;

	*called = true;
	assert(args != NULL);
	assert(ucl_object_toboolean(ucl_object_lookup(args, "flag")));
	return true;
}

static void
test_argument_depth(void)
{
	char paths[UCL_MAX_RECURSION][64], content[128];
	struct ucl_parser *parser;
	bool called = false;
	int i, fd;

	/* The last file can still use a macro without including another file. */
	strcpy(content, ".check(flag=true) \"value\"\n");
	for (i = 0; i < UCL_MAX_RECURSION; i++) {
		strcpy(paths[i], "/tmp/ucl_macro_depth.XXXXXX");
		fd = mkstemp(paths[i]);
		assert(fd >= 0);
		assert(write(fd, content, strlen(content)) == (ssize_t) strlen(content));
		close(fd);
		snprintf(content, sizeof(content), ".include \"%s\"\n", paths[i]);
	}

	parser = ucl_parser_new(0);
	assert(ucl_parser_register_macro(parser, "check", check_args, &called));
	assert(ucl_parser_add_file(parser, paths[UCL_MAX_RECURSION - 1]));
	assert(called && ucl_parser_get_error(parser) == NULL);
	ucl_parser_free(parser);
	for (i = 0; i < UCL_MAX_RECURSION; i++) {
		unlink(paths[i]);
	}

	/* A failed argument parse must stop before dispatching the macro. */
	called = false;
	parser = ucl_parser_new(0);
	assert(ucl_parser_register_macro(parser, "check", check_args, &called));
	assert(!ucl_parser_add_string(parser, ".check(flag=]) \"value\"", 0));
	assert(!called && ucl_parser_get_error(parser) != NULL);
	ucl_parser_free(parser);
}

static void
test_nested_arguments(void)
{
	char input[32 * (UCL_MAX_RECURSION + 1)] = "";
	struct ucl_parser *parser = ucl_parser_new(0);
	unsigned i;

	for (i = 0; i <= UCL_MAX_RECURSION; i++) {
		strcat(input, ".priority(");
	}
	strcat(input, "priority=1");
	for (i = 0; i <= UCL_MAX_RECURSION; i++) {
		strcat(input, ") \"1\"");
	}
	assert(!ucl_parser_add_string(parser, input, 0));
	assert(ucl_parser_get_error(parser) != NULL);
	assert(strstr(ucl_parser_get_error(parser), "maximum macro argument nesting"));
	ucl_parser_free(parser);
}

int
main(void)
{
	char path[] = "/tmp/ucl_macro_args_include.XXXXXX";
	char empty[] = "/tmp/ucl_macro_args_empty.XXXXXX";
	char content[256];
	struct ucl_parser *parser;
	int fd, efd;
	bool ok;

	fd = mkstemp(path);
	efd = mkstemp(empty);
	if (fd < 0 || efd < 0) {
		perror("mkstemp");
		return EXIT_FAILURE;
	}
	close(efd);

	snprintf(content, sizeof(content), ".include(.include \"%s\") \"%s\"\n",
			 path, empty);
	if (write(fd, content, strlen(content)) != (ssize_t) strlen(content)) {
		perror("write");
		return EXIT_FAILURE;
	}
	close(fd);

	parser = ucl_parser_new(0);
	ok = ucl_parser_add_file(parser, path);
	unlink(path);
	unlink(empty);
	if (ok) {
		fprintf(stderr, "self-including macro arguments were accepted\n");
		ucl_parser_free(parser);
		return EXIT_FAILURE;
	}
	if (ucl_parser_get_error(parser) == NULL ||
		strstr(ucl_parser_get_error(parser), "maximum include nesting limit") == NULL) {
		fprintf(stderr, "expected include nesting error\n");
		ucl_parser_free(parser);
		return EXIT_FAILURE;
	}
	ucl_parser_free(parser);

	test_argument_depth();
	test_nested_arguments();
	return EXIT_SUCCESS;
}
