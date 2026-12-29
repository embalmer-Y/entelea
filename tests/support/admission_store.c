/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_fixture.h>

static entelea_result_t read_head(void *context, unsigned int copy, size_t *out)
{
	struct test_medium *m = context;

	if (copy > 1 || m->fault == HEAD_IO)
		return ENTELEA_E_IO;
	if (m->fault == VERIFY_IO && m->commits)
		return ENTELEA_E_IO;
	*out = m->heads[copy];
	return ENTELEA_OK;
}

static entelea_result_t
read_slot(void *context, unsigned int copy, size_t index, uint8_t *out,
	  size_t capacity, size_t *size)
{
	struct test_medium *m = context;
	struct test_slot *s;

	if (copy > 1 || index >= 4 || m->fault == READ_IO)
		return ENTELEA_E_IO;
	s = &m->copies[copy][index];
	if (s->length > capacity)
		return ENTELEA_E_CORRUPT;
	memcpy(out, s->data, s->length);
	*size = s->length;
	if (m->fault == BAD_READBACK && copy && s->length)
		out[0] ^= 1;
	return ENTELEA_OK;
}

static entelea_result_t stage(void *context, unsigned int copy, size_t index,
			      size_t offset, const uint8_t *data, size_t size)
{
	struct test_medium *m = context;
	struct test_slot *s;

	if (copy > 1 || index >= 4 || index != m->heads[copy])
		return ENTELEA_E_CONFLICT;
	m->stages++;
	if (m->fault == NO_WRITE)
		return ENTELEA_E_IO;
	s = &m->copies[copy][index];
	if ((offset && offset != s->length) || offset > sizeof(s->data) ||
	    size > sizeof(s->data) - offset)
		return ENTELEA_E_RANGE;
	if (m->fault == PARTIAL) {
		s->length = size / 2;
		memcpy(s->data, data, s->length);
		return ENTELEA_E_IO;
	}
	if (offset && m->fault == AUDIT_FULL)
		return ENTELEA_E_NOMEM;
	if (offset && copy && m->fault == AUDIT_IO)
		return ENTELEA_E_IO;
	memcpy(s->data + offset, data, size);
	s->length = offset + size;
	return ENTELEA_OK;
}

static entelea_result_t commit(void *context, size_t index)
{
	struct test_medium *m = context;

	m->commits++;
	if (m->heads[0] != index || m->heads[1] != index)
		return ENTELEA_E_CONFLICT;
	if (m->fault == LOST_BEFORE_COMMIT)
		return ENTELEA_E_IO;
	if (m->fault == NO_ADVANCE)
		return ENTELEA_OK;
	m->heads[0]++;
	if (m->fault == SPLIT_COMMIT)
		return ENTELEA_E_IO;
	m->heads[1]++;
	return m->fault == LOST_AFTER_COMMIT ? ENTELEA_E_IO : ENTELEA_OK;
}

struct entelea_journal test_journal(struct test_medium *medium)
{
	return (struct entelea_journal){
		.context = medium,
		.capacity = 4,
		.head = read_head,
		.read = read_slot,
		.stage = stage,
		.commit = commit,
		.sha256 = test_sha256,
	};
}
