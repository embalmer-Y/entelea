/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/delivery.h>

#include <entelea/digest.h>

/* 本地算法编号需显式映射。实际范围来自存放数组，不来自声明。 */
static struct entelea_digest_ref
reference(const struct entelea_delivery_digest *digest)
{
	bool sha256 = digest->algorithm_id == ENTELEA_DELIVERY_SHA256;

	return (struct entelea_digest_ref){
		.algorithm_id = sha256 ? ENTELEA_DIGEST_SHA256 : 0,
		.byte_length = digest->byte_length,
		.bytes = { digest->bytes, sizeof(digest->bytes) },
	};
}

static bool digest_valid(const struct entelea_delivery_digest *digest)
{
	struct entelea_digest_ref ref = reference(digest);

	return entelea_digest_validate(&ref) == ENTELEA_OK;
}

static bool package_valid(const struct entelea_delivery_package *package)
{
	return package->device_id && package->app_id && package->version &&
	       package->platform_id && package->permissions_id &&
	       package->budget_id && package->slot && package->generation &&
	       digest_valid(&package->archive) &&
	       digest_valid(&package->manifest) &&
	       digest_valid(&package->payload);
}

static bool digest_equal(const struct entelea_delivery_digest *actual,
			 const struct entelea_delivery_digest *approved)
{
	struct entelea_digest_ref left = reference(actual);
	struct entelea_digest_ref right = reference(approved);
	bool same;

	/* 两份包已分别通过格式检查，此处只判定同一类内容是否相符。 */
	return !entelea_digest_equal(&left, &right, &same) && same;
}

entelea_result_t
entelea_delivery_check_qualification(
	const struct entelea_delivery_package *package,
	const struct entelea_delivery_qualification *qualification,
	entelea_instant_t now, const struct entelea_timebase *current)
{
	const struct entelea_delivery_package *approved;
	entelea_result_t result;
	int order;

	if (!package || !qualification)
		return ENTELEA_E_INVALID;
	if (qualification->revoked)
		return ENTELEA_E_STALE;
	if (!qualification->granted)
		return ENTELEA_E_PERM;

	approved = &qualification->package;
	if (!package_valid(package) || !package_valid(approved))
		return ENTELEA_E_INVALID;

	/*
	 * 当前资格限于测试部署。资格记录和实际安装包都必须明确标注，
	 * 且权限、预算与运行平台不能从其他部署借用。
	 */
	if (!package->test_only || !approved->test_only ||
	    package->device_id != approved->device_id ||
	    package->app_id != approved->app_id ||
	    package->platform_id != approved->platform_id ||
	    package->permissions_id != approved->permissions_id ||
	    package->budget_id != approved->budget_id)
		return ENTELEA_E_PERM;

	/* 同版本也可能已经换槽或重装，不能沿用原部署的确认。 */
	if (package->version != approved->version ||
	    package->slot != approved->slot ||
	    package->generation != approved->generation)
		return ENTELEA_E_STALE;

	/*
	 * 包、清单与载荷分别绑定。版本和部署槽相同也不能替代这三项
	 * 内容核对，尤其不能借同一载荷替换权限清单。
	 */
	if (!digest_equal(&package->archive, &approved->archive) ||
	    !digest_equal(&package->manifest, &approved->manifest) ||
	    !digest_equal(&package->payload, &approved->payload))
		return ENTELEA_E_INVALID_SIG;

	result = entelea_instant_compare(now, current, qualification->expires,
					 &qualification->timebase, current,
					 &order);
	if (result != ENTELEA_OK)
		return result;
	return order < 0 ? ENTELEA_OK : ENTELEA_E_STALE;
}
