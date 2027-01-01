/* Copyright (c) 2026, Vsevolod Stakhov
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *       * Redistributions of source code must retain the above copyright
 *         notice, this list of conditions and the following disclaimer.
 *       * Redistributions in binary form must reproduce the above copyright
 *         notice, this list of conditions and the following disclaimer in the
 *         documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED ''AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "ucl.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <string.h>

static int freed;

static void
ud_dtor(void *ptr)
{
	(void) ptr;
	freed++;
}

static void
test_normal_ref_unref(void)
{
	ucl_object_t *obj;

	assert(ucl_object_ref(NULL) == NULL);
	ucl_object_unref(NULL);

	freed = 0;
	obj = ucl_object_new_userdata(ud_dtor, NULL, NULL);
	assert(obj != NULL);
	assert(obj->ref == 1);

	assert(ucl_object_ref(obj) == obj);
	assert(obj->ref == 2);
	assert(ucl_object_ref(obj) == obj);
	assert(obj->ref == 3);

	ucl_object_unref(obj);
	assert(obj->ref == 2);
	assert(freed == 0);

	ucl_object_unref(obj);
	assert(obj->ref == 1);
	assert(freed == 0);

	ucl_object_unref(obj);
	assert(freed == 1);
}

static void
test_ref_saturates_at_max(void)
{
	ucl_object_t *obj;
	const ucl_object_t *val;

	obj = ucl_object_new();
	assert(obj != NULL);
	assert(ucl_object_insert_key(obj, ucl_object_fromint(42), "k", 1, true));

	/* Approach UINT32_MAX without running 2^32 iterations */
	obj->ref = UINT32_MAX - 1;

	assert(ucl_object_ref(obj) == obj);
	assert(obj->ref == UINT32_MAX);

	/* Further refs must saturate rather than wrapping to 0 / 1 */
	assert(ucl_object_ref(obj) == obj);
	assert(obj->ref == UINT32_MAX);
	assert(ucl_object_ref(obj) == obj);
	assert(obj->ref == UINT32_MAX);

	/* Unreffing a saturated object must neither decrement nor free it */
	ucl_object_unref(obj);
	assert(obj->ref == UINT32_MAX);
	ucl_object_unref(obj);
	assert(obj->ref == UINT32_MAX);

	val = ucl_object_lookup(obj, "k");
	assert(val != NULL);
	assert(ucl_object_toint(val) == 42);

	/* Reset refcount so LeakSanitizer does not report this test object */
	obj->ref = 1;
	ucl_object_unref(obj);
}

static void
test_saturated_child_survives_parent_unref(void)
{
	ucl_object_t *parent, *arr, *child, *elem;

	freed = 0;

	parent = ucl_object_new();
	child = ucl_object_new_userdata(ud_dtor, NULL, NULL);
	assert(parent != NULL && child != NULL);
	assert(ucl_object_insert_key(parent, child, "c", 1, true));

	arr = ucl_object_typed_new(UCL_ARRAY);
	elem = ucl_object_new_userdata(ud_dtor, NULL, NULL);
	assert(arr != NULL && elem != NULL);
	assert(ucl_array_append(arr, elem));

	child->ref = UINT32_MAX - 1;
	assert(ucl_object_ref(child) == child);
	assert(ucl_object_ref(child) == child);
	assert(child->ref == UINT32_MAX);

	elem->ref = UINT32_MAX - 1;
	assert(ucl_object_ref(elem) == elem);
	assert(ucl_object_ref(elem) == elem);
	assert(elem->ref == UINT32_MAX);

	/* Dropping containers goes through ucl_dtor_worklist_unref() */
	ucl_object_unref(parent);
	ucl_object_unref(arr);

	assert(freed == 0);
	assert(child->ref == UINT32_MAX);
	assert(elem->ref == UINT32_MAX);

	/* Release cleanly for LeakSanitizer */
	child->ref = 1;
	ucl_object_unref(child);
	elem->ref = 1;
	ucl_object_unref(elem);
	assert(freed == 2);
}

static void
test_ephemeral_ref(void)
{
	ucl_object_t eph;
	ucl_object_t *copy;

	memset(&eph, 0, sizeof(eph));
	eph.type = UCL_INT;
	eph.value.iv = 7;
	eph.flags = UCL_OBJECT_EPHEMERAL;

	copy = ucl_object_ref(&eph);
	assert(copy != NULL);
	assert(copy != &eph);
	assert((copy->flags & UCL_OBJECT_EPHEMERAL) == 0);
	assert(copy->ref == 1);
	assert(ucl_object_toint(copy) == 7);

	ucl_object_unref(copy);
}

int
main(void)
{
	test_normal_ref_unref();
	test_ref_saturates_at_max();
	test_saturated_child_survives_parent_unref();
	test_ephemeral_ref();
	return 0;
}
