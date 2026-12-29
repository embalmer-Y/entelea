/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_DISCOVERY_FIXTURE_H
#define ENTELEA_TEST_DISCOVERY_FIXTURE_H

#include <entelea/delivery.h>
#include <entelea/identity.h>

#include <stdio.h>
#include <string.h>

/* 只供离线测试。失败时保留触发断言的用例位置，开启 NDEBUG 也执行。 */
#define CHECK(test)							\
	do {								\
		if (!(test)) {						\
			fprintf(stderr, "%s:%d: %s\n", __func__,	\
				__LINE__, #test);			\
			return false;					\
		}							\
	} while (0)

static const struct entelea_timebase mapping = {
	.clock_id = 7,
	.ticks_per_second = 1000,
	.epoch = 3,
	.valid = true,
};

static const entelea_instant_t before = { 7, 19 };
static const entelea_instant_t boundary = { 7, 20 };

/* 故意使用超过 32 位的设备号。调用者与提供者分别有自己的实例号。 */
static const struct entelea_principal observer_client = {
	.device_id = UINT64_C(0x100000007),
	.subject_id = 31,
	.instance_id = 32,
	.generation = 33,
	.credential_revision = 34,
	.security_revision = 35,
	.revocation_epoch = 36,
	.scope_id = 37,
};

/*
 * 三组 SHA-256 输入为注释中的 ASCII 字节，无引号、换行或结尾零。
 * 它们是供比对的固定向量，不构成可安装的软件包或验签结果。
 */
static const struct entelea_delivery_package observer_package = {
	.device_id = UINT64_C(0x100000007),
	.app_id = 41,
	.version = 42,
	.platform_id = 43,
	.permissions_id = 44,
	.budget_id = 45,
	.slot = 46,
	.generation = 47,
	.test_only = true,
	.archive = {	/* "slip-observer-test" */
		.algorithm_id = ENTELEA_DELIVERY_SHA256,
		.byte_length = 32,
		.bytes = {
			0x02, 0x72, 0x25, 0xe8, 0x85, 0x61, 0xbb, 0x00,
			0x3c, 0x97, 0x49, 0x69, 0x87, 0x24, 0x1e, 0x58,
			0x59, 0xc5, 0xa5, 0x15, 0x81, 0xda, 0x41, 0x41,
			0xd9, 0x34, 0x10, 0x2e, 0xc8, 0xd9, 0x13, 0x5c,
		},
	},
	.manifest = {	/* "read-only tactile window -> slip indication" */
		.algorithm_id = ENTELEA_DELIVERY_SHA256,
		.byte_length = 32,
		.bytes = {
			0xce, 0x85, 0xe1, 0x89, 0xec, 0x35, 0x1d, 0x34,
			0x7a, 0x3d, 0x5e, 0x8a, 0xfe, 0x29, 0xa7, 0xe7,
			0x95, 0xe2, 0x8e, 0x1f, 0x3e, 0xd8, 0x27, 0x82,
			0x78, 0xf6, 0x9c, 0xbd, 0xda, 0xab, 0x10, 0x30,
		},
	},
	.payload = {	/* "offline fixture payload" */
		.algorithm_id = ENTELEA_DELIVERY_SHA256,
		.byte_length = 32,
		.bytes = {
			0xda, 0xaf, 0xe4, 0x7f, 0xbe, 0x45, 0xab, 0x81,
			0x23, 0x6b, 0x4a, 0xee, 0x11, 0xeb, 0x91, 0x1e,
			0x04, 0x69, 0xa2, 0xc3, 0x43, 0x4d, 0x7c, 0xbc,
			0x2e, 0xc1, 0x23, 0x4b, 0x66, 0xec, 0x66, 0x63,
		},
	},
};

#endif /* ENTELEA_TEST_DISCOVERY_FIXTURE_H */
