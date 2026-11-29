/* SPDX-License-Identifier: Apache-2.0 */
/* R13 框架合同验收（native_sim 面）：配置矩阵自洽 + 已交付机制的关键
 * 合同跨面复验（监督/保护/存储/权限/经历/情感/试用——每面一项代表性断言；
 * 硬件/产品验收归 owner 闸）。
 * 2026-11-29：媒体、任务、网络依赖状态、辅助智能四个面已按 owner 决定删除
 * （Sensorimotor、Action Broker、Communication、AI Core 均重新实现，不复用旧代码），
 * 对应的代表性断言随之移除；新模块实现时须重新补上跨面复验。 */
#include <string.h>
#include <zephyr/ztest.h>
#include <entelea/affect.h>
#include <entelea/appstore.h>
#include <entelea/config_matrix.h>
#include <entelea/delivery.h>
#include <entelea/memory.h>
#include <entelea/principal.h>
#include <entelea/safety.h>
#include <entelea/supervision.h>

static void *
r13_setup(void)
{
	entelea_safety_test_reset();
	entelea_perm_test_reset();
	entelea_mem_test_reset();
	entelea_affect_test_reset();
	entelea_trial_test_reset();
	return NULL;
}

ZTEST(framework_r13, test_config_matrix)
{
	zassert_true(entelea_config_valid(&ENTELEA_CONFIG_MINIMAL_ASSIST));
	zassert_true(entelea_config_valid(&ENTELEA_CONFIG_FULL_SIMULATED));
	/* 依赖自洽负测。 */
	entelea_config_t bad = ENTELEA_CONFIG_MINIMAL_ASSIST;

	bad.storage = false;
	bad.delivery = true;
	zassert_false(entelea_config_valid(&bad), "试用无存储不自洽");
	bad = ENTELEA_CONFIG_MINIMAL_ASSIST;
	bad.affect = true;
	zassert_false(entelea_config_valid(&bad), "情感无经历不自洽");
	zassert_ok(strcmp(entelea_config_name(&ENTELEA_CONFIG_MINIMAL_ASSIST),
			  "minimal-assist"));
	zassert_ok(strcmp(entelea_config_name(&ENTELEA_CONFIG_FULL_SIMULATED),
			  "full-simulated"));
	zassert_false(entelea_config_valid(NULL));
}

ZTEST(framework_r13, test_cross_mechanism_contract_representative)
{
	/* R02 保护：安全态拒。 */
	static const entelea_out_channel_t ch = {
		.uid = "k",
		.kind = ENTELEA_CH_GPIO,
		.poweron = { .b = false },
		.linkloss = { .b = false },
		.fault = { .b = false },
	};
	zassert_equal(entelea_safety_register_channel(&ch), ENTELEA_OK);
	zassert_equal(
		entelea_safety_commit("k", (entelea_out_value_t) { .b = 1 }),
		ENTELEA_E_STATE, "R02 安全态拒");

	/* R04 权限：域外句柄拒。 */
	zassert_equal(entelea_perm_check((entelea_principal_t) { 9, 9 },
					 ENTELEA_PERM_GPIO, ENTELEA_PERM_WRITE,
					 0),
		      ENTELEA_E_PERM, "R04 域外句柄");

	/* R10 经历：无同意不保存。 */
	entelea_mem_entry_t e;

	memset(&e, 0, sizeof(e));
	e.len = 4;
	zassert_equal(entelea_mem_write(false, &e), ENTELEA_E_PERM,
		      "R10 同意门");

	/* R11 情感：确定性中位。 */
	entelea_affect_state_t af;

	entelea_affect_get(&af);
	zassert_equal(af.level[0], 50, "R11 中位基线");

	/* R12 试用：确认前不生效（执行门拒），确认展示对象后生效。 */
	entelea_trial_candidate_t tc;
	entelea_trial_candidate_t shown;

	memset(&tc, 0, sizeof(tc));
	tc.digest[0] = 0x5A;
	tc.slot = 0;
	tc.budget_steps = 1000;
	zassert_equal(entelea_trial_submit_with_digest_for_test(&tc),
		      ENTELEA_OK);
	zassert_equal(entelea_trial_gate(0, tc.digest), ENTELEA_E_PERM,
		      "R12 确认前门拒");
	entelea_trial_current(&shown);
	zassert_equal(entelea_trial_confirm(&shown), ENTELEA_OK);
	zassert_equal(entelea_trial_state(), ENTELEA_TRIAL_ACTIVE,
		      "R12 确认后 ACTIVE");
	zassert_equal(entelea_trial_gate(0, tc.digest), ENTELEA_OK,
		      "R12 确认后门放行同字节");
	zassert_equal(entelea_trial_submit_with_digest_for_test(&tc),
		      ENTELEA_E_BUSY, "R12 单候选");
}

ZTEST_SUITE(framework_r13, NULL, r13_setup, NULL, NULL, NULL);
