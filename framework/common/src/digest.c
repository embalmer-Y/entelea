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

entelea_result_t entelea_digest_equal(const struct entelea_digest_ref *left,
				      const struct entelea_digest_ref *right,
				      bool *out)
{
	if (!out || entelea_digest_validate(left) ||
	    entelea_digest_validate(right))
		return ENTELEA_E_INVALID;

	/* 两侧都已通过各自的长度检查。只比较内容，不比较指针或填充。 */
	*out = left->algorithm_id == right->algorithm_id &&
	       left->bytes.size == right->bytes.size &&
	       !memcmp(left->bytes.data, right->bytes.data, left->bytes.size);
	return ENTELEA_OK;
}
