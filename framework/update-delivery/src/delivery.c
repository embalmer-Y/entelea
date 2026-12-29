/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/delivery.h>

#include <string.h>

/* 长度先通过固定上限检查，绝不拿外部提供的长度作为比较范围。 */
static bool digest_valid(const struct entelea_delivery_digest *digest)
{
	return digest->algorithm_id == ENTELEA_DELIVERY_SHA256 &&
	       digest->byte_length == sizeof(digest->bytes);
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

static bool digest_equal(const struct entelea_delivery_digest *a,
			 const struct entelea_delivery_digest *b)
{
	/* 两侧均已核对算法和长度。只比较原始字节，避开结构体填充。 */
	return memcmp(a->bytes, b->bytes, sizeof(a->bytes)) == 0;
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
