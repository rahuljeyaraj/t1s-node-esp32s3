/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * A small test harness. CHECK() counts a check and reports a failed one
 * with its file and line; T_RUN() runs a test function; t_done() prints
 * the totals and gives the program's exit status.
 */

#ifndef T_H
#define T_H

#include <stdio.h>
#include <stdlib.h>

static int t_checks;
static int t_failed;

#define CHECK(cond)                                                            \
	do {                                                                   \
		t_checks++;                                                    \
		if (!(cond)) {                                                 \
			t_failed++;                                            \
			fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, \
			    __LINE__, #cond);                                  \
		}                                                              \
	} while (0)

#define T_RUN(fn)                                                             \
	do {                                                                  \
		int before = t_failed;                                        \
		fn();                                                         \
		printf("%s %s\n", t_failed == before ? "ok  " : "FAIL", #fn); \
	} while (0)

static inline int
t_done(void)
{
	printf("%d checks, %d failed\n", t_checks, t_failed);
	return (t_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
}

#endif /* T_H */
