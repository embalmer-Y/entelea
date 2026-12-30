/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/digest.h>

#include <string.h>

entelea_result_t
entelea_digest_validate(const struct entelea_digest_ref *ref)
{
	if (!ref || ref->algorithm_id != ENTELEA_DIGEST_SHA256 ||
	    ref->byte_length != ENTELEA_SHA256_BYTES ||
	    !ref->bytes.data || ref->bytes.size != ref->byte_length)
		return ENTELEA_E_INVALID;
	return ENTELEA_OK;
}

entelea_result_t entelea_digest_equal(const struct entelea_digest_ref *a,
				      const struct entelea_digest_ref *b,
				      bool *out)
{
	if (!out || entelea_digest_validate(a) || entelea_digest_validate(b))
		return ENTELEA_E_INVALID;

	/* 两侧都已通过各自的长度检查。只比较内容，不比较指针或填充。 */
	*out = a->algorithm_id == b->algorithm_id &&
	       a->bytes.size == b->bytes.size &&
	       !memcmp(a->bytes.data, b->bytes.data, a->bytes.size);
	return ENTELEA_OK;
}
