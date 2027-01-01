/* SPDX-License-Identifier: Apache-2.0 */
#include <discovery_fixture.h>

/* 每轮先恢复独立的合格包，再替换一个字段，避免多个错误互相掩盖。 */
static const struct entelea_delivery_package *const installed =
	&observer_package;

static bool check_digest(const struct entelea_delivery_qualification *approved)
{
	struct entelea_delivery_package pkg;
	struct entelea_delivery_digest *parts[] = {
		&pkg.archive, &pkg.manifest, &pkg.payload,
	};
	size_t i, j;

	for (i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		struct entelea_delivery_digest *part = parts[i];

		pkg = *installed;
		/* 逐字节篡改，尤其检查比较没有漏掉最后一个字节。 */
		for (j = 0; j < sizeof(part->bytes); j++) {
			part->bytes[j] ^= 1;
			CHECK(entelea_delivery_check_qualification(
				&pkg, approved, before, &mapping) ==
				ENTELEA_E_INVALID_SIG);
			part->bytes[j] ^= 1;
		}
		part->algorithm_id = 2;
		CHECK(entelea_delivery_check_qualification(
			&pkg, approved, before, &mapping) == ENTELEA_E_INVALID);
		part->algorithm_id = ENTELEA_DELIVERY_SHA256;
		part->byte_length = 31;
		CHECK(entelea_delivery_check_qualification(
			&pkg, approved, before, &mapping) == ENTELEA_E_INVALID);
		part->byte_length = UINT32_MAX;
		CHECK(entelea_delivery_check_qualification(
			&pkg, approved, before, &mapping) == ENTELEA_E_INVALID);
	}
	return true;
}

static bool
check_deployment(const struct entelea_delivery_qualification *qualification)
{
	struct entelea_delivery_package pkg;
	uint64_t *fields[] = {
		&pkg.device_id, &pkg.app_id, &pkg.platform_id,
		&pkg.permissions_id, &pkg.budget_id,
		&pkg.version, &pkg.slot, &pkg.generation,
	};
	size_t i;

	/* 同一份包换设备或预算不会继承权限，换部署代次则旧引用失效。 */
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		pkg = *installed;
		*fields[i] ^= UINT64_C(1) << 63;
		CHECK(entelea_delivery_check_qualification(
			&pkg, qualification, before, &mapping) ==
			(i < 5 ? ENTELEA_E_PERM : ENTELEA_E_STALE));
		*fields[i] = 0;
		CHECK(entelea_delivery_check_qualification(
			&pkg, qualification, before,
			&mapping) == ENTELEA_E_INVALID);
	}
	pkg = *installed;
	pkg.test_only = false;
	CHECK(entelea_delivery_check_qualification(&pkg, qualification,
						   before, &mapping) ==
	      ENTELEA_E_PERM);
	return true;
}

static bool check_qualification(void)
{
	struct entelea_delivery_qualification qualification = {
		.package = observer_package,
		.granted = true,
		.expires = boundary,
		.timebase = mapping,
	};

	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) == ENTELEA_OK);
	CHECK(check_digest(&qualification) && check_deployment(&qualification));
	CHECK(entelea_delivery_check_qualification(
		NULL, &qualification, before, &mapping) == ENTELEA_E_INVALID);
	CHECK(entelea_delivery_check_qualification(
		installed, NULL, before, &mapping) == ENTELEA_E_INVALID);
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, boundary, &mapping) ==
	      ENTELEA_E_STALE);
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, NULL) ==
	      ENTELEA_E_UNAVAILABLE);

	qualification.granted = false;
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) == ENTELEA_E_PERM);
	qualification.granted = true;
	qualification.revoked = true;
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) ==
	      ENTELEA_E_STALE);
	qualification.revoked = false;
	qualification.package.test_only = false;
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) == ENTELEA_E_PERM);
	qualification.package = *installed;
	qualification.package.manifest.byte_length = 0;
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) ==
	      ENTELEA_E_INVALID);
	qualification.package = *installed;
	qualification.timebase.ticks_per_second++;
	CHECK(entelea_delivery_check_qualification(
		installed, &qualification, before, &mapping) ==
	      ENTELEA_E_STALE);
	return true;
}

int main(void)
{
	return check_qualification() ? 0 : 1;
}
