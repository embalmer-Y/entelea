/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_vector.h>

#include <windows.h>
#include <bcrypt.h>

/* Windows CNG 的输入形参未标 const。只把本地有界副本交给系统。 */
entelea_result_t test_sha256(const uint8_t *data, size_t size, uint8_t out[32])
{
	uint8_t input[1024], digest[32];

	if (!data || !out || size > sizeof(input))
		return ENTELEA_E_INVALID;
	memcpy(input, data, size);
	if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, input, (ULONG)size,
		       digest, sizeof(digest)) != 0)
		return ENTELEA_E_IO;
	memcpy(out, digest, sizeof(digest));
	return ENTELEA_OK;
}
