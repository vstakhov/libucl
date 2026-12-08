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
	if (ucl_parser_get_error(parser) == NULL) {
		fprintf(stderr, "no error reported\n");
		ucl_parser_free(parser);
		return EXIT_FAILURE;
	}
	ucl_parser_free(parser);

	return EXIT_SUCCESS;
}
