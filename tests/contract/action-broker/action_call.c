/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_vector.h>

#include "call_encode.h"
#include "request_body.h"

static bool reject(const uint8_t *data, size_t size, entelea_result_t expected)
{
	struct entelea_action_envelope out;
	uint8_t saved[sizeof(out)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	CHECK(entelea_action_envelope_decode(data, size, &out) == expected);
	CHECK(!memcmp(saved, &out, sizeof(out)));
	return true;
}

static bool check_format(void)
{
	/*
	 * 下标是固定样例中十六个外层键的位置。独立列出，
	 * 避免用被测解码器反推输入位置，漏掉意外跳过的键。
	 */
	static const size_t keys[] = {
		1, 3, 18, 22, 26, 65, 91, 126, 144, 179, 195, 202, 206, 209,
		216, 218,
	};
	struct entelea_action_request fragment = { .request_id = 82 };
	size_t offset = SIZE_MAX;
	struct entelea_action_envelope envelope;
	struct entelea_call_bytes encoded;
	uint8_t data[ENTELEA_CALL_MAX_BYTES + 1] = { 0 };
	size_t i;

	/* 两个外层共用的读取入口也须防止偏移减法下溢。 */
	CHECK(entelea_request_body_read(message, sizeof(message), &offset,
					&fragment) == ENTELEA_E_INVALID);
	CHECK(offset == SIZE_MAX && fragment.request_id == 82);
	CHECK(reject(NULL, 0, ENTELEA_E_INVALID));
	CHECK(entelea_action_envelope_decode(message, sizeof(message), NULL) ==
	      ENTELEA_E_INVALID);
	memcpy(data, message, sizeof(message));
	for (i = 0; i < sizeof(message); i++)
		CHECK(reject(data, i, ENTELEA_E_INVALID));
	CHECK(reject(data, sizeof(message) + 1, ENTELEA_E_INVALID));
	CHECK(reject(data, sizeof(data), ENTELEA_E_RANGE));
	CHECK(!memcmp(data, message, sizeof(message)));
	for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		/* 重复前一个编号，首项则换成零。 */
		data[keys[i]]--;
		CHECK(reject(data, sizeof(message), ENTELEA_E_INVALID));
		data[keys[i]]++;
	}
	data[0] = 0xa2;
	CHECK(entelea_action_envelope_decode_request(data, 18, &fragment) ==
	      ENTELEA_OK);
	CHECK(reject(data, 18, ENTELEA_E_INVALID));
	data[0] = 0xb0;

	/*
	 * 这里测的是原只读入口。通用入口已能读取格式 2，
	 * 旧入口仍须拒绝它，不能把两套扩展字段混合解释。
	 */
	data[2] = 2;
	CHECK(reject(data, 4, ENTELEA_E_UNSUPPORTED));
	data[2] = 1;
	data[9] = ENTELEA_ACTION_PLATFORM_OPERATION;
	CHECK(reject(data, sizeof(message), ENTELEA_E_INVALID));
	data[9] = 1;

	/*
	 * 偏移 180 处的资源数组少一项，偏移 127 处的参数串
	 * 多一字节。两次分别只修改长度头，检验固定形状约束。
	 */
	data[180] = 0x81;
	CHECK(reject(data, sizeof(message), ENTELEA_E_INVALID));
	data[180] = 0x82;
	data[127] = 0x51;
	CHECK(reject(data, sizeof(message), ENTELEA_E_INVALID));

	/* 完整保留后续字节，只把接口版本改成非最短整数或超宽整数。 */
	memcpy(data, message, 86);
	data[86] = 0x18;
	memcpy(data + 87, message + 86, sizeof(message) - 86);
	CHECK(reject(data, sizeof(message) + 1, ENTELEA_E_INVALID));
	data[86] = 0x1b;
	memset(data + 87, 0, 8);
	data[90] = 1;
	memcpy(data + 94, message + 86, sizeof(message) - 86);
	CHECK(reject(data, sizeof(message) + 8, ENTELEA_E_INVALID));

	memcpy(data, message, sizeof(message));
	CHECK(entelea_action_envelope_decode(data, sizeof(message),
					     &envelope) ==
	      ENTELEA_OK);
	memset(data, 0, sizeof(data));
	CHECK(envelope.request.request_id == 41 && envelope.request.idempotent);
	CHECK(envelope.target.device == UINT64_C(0x100000007));
	CHECK(envelope.target.operation == 54 && envelope.target.version == 2);
	CHECK(envelope.arguments[7] == 71 && envelope.arguments[15] == 72);
	CHECK(envelope.budget.cpu_us == 100 &&
	      envelope.budget.memory_bytes == 4096);
	CHECK(envelope.approval == 91 && envelope.permit == 92);
	CHECK(entelea_action_envelope_validate(&envelope, &requirements) ==
	      ENTELEA_OK);
	entelea_call_encode(&envelope, &encoded);
	CHECK(encoded.size == sizeof(message));
	CHECK(!memcmp(encoded.data, message, sizeof(message)));

	/* 宽整数往返保持原值，幂等布尔与版本互不影响。 */
	envelope.request.idempotent = false;
	envelope.request.request_id = UINT64_MAX;
	envelope.idempotency_key = UINT32_MAX;
	envelope.target.version = UINT16_MAX;
	entelea_call_encode(&envelope, &encoded);
	CHECK(entelea_action_envelope_decode(encoded.data,
					     encoded.size, &envelope)
	      == ENTELEA_OK);
	CHECK(!envelope.request.idempotent);
	CHECK(envelope.request.request_id == UINT64_MAX);
	CHECK(envelope.target.version == UINT16_MAX);
	CHECK(envelope.idempotency_key == UINT32_MAX);
	return true;
}

static entelea_result_t bad_digest(const uint8_t *data, size_t size,
				   uint8_t out[32])
{
	(void)data;
	(void)size;
	(void)out;
	return ENTELEA_PENDING;
}

/*
 * 编码正确只能保证字段可解析。逐项改变内存对象或可信要求，
 * 区分目标不支持、代际过期、语义冲突、摘要失配与权限不足。
 */
static bool check_meaning(void)
{
	struct entelea_action_envelope original, envelope;
	struct entelea_call_requirements changed_requirements = requirements;
	size_t i;

	CHECK(entelea_action_envelope_decode(message, sizeof(message),
					     &original) == ENTELEA_OK);
	CHECK(entelea_action_envelope_validate(NULL, &changed_requirements) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_action_envelope_validate(&original, NULL) ==
	      ENTELEA_E_INVALID);
	envelope = original;
	envelope.origin = 99;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_INVALID);
	envelope = original;
	envelope.target.device++;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_PERM);
	envelope = original;
	envelope.target.version = 1;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_UNSUPPORTED);
	envelope = original;
	envelope.target.generation++;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_STALE);
	envelope = original;
	envelope.target.output = 64;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_INVALID);
	envelope = original;
	envelope.arguments[7]++;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_INVALID_SIG);
	envelope = original;
	envelope.arguments_digest[31] ^= 1;
	CHECK(entelea_action_envelope_validate(&envelope,
					       &changed_requirements) ==
	      ENTELEA_E_INVALID_SIG);
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		envelope = original;
		envelope.resources[i].revision++;
		CHECK(entelea_action_envelope_validate(&envelope,
						       &changed_requirements) ==
		      ENTELEA_E_STALE);
		envelope = original;
		envelope.resources[i].constraint++;
		CHECK(entelea_action_envelope_validate(&envelope,
						       &changed_requirements) ==
		      ENTELEA_E_INVALID);
		envelope = original;
		envelope.resources[i] = envelope.resources[1 - i];
		CHECK(entelea_action_envelope_validate(&envelope,
						       &changed_requirements) ==
		      ENTELEA_E_INVALID);
	}
	changed_requirements.window_id++;
	CHECK(entelea_action_envelope_validate(&original,
					       &changed_requirements) ==
	      ENTELEA_E_PERM);
	changed_requirements.sha256 = bad_digest;
	CHECK(entelea_action_envelope_validate(&original,
					       &changed_requirements) ==
	      ENTELEA_E_STATE);
	changed_requirements.sha256 = NULL;
	CHECK(entelea_action_envelope_validate(&original,
					       &changed_requirements) ==
	      ENTELEA_E_UNAVAILABLE);
	return true;
}

int main(void)
{
	return check_format() && check_meaning() ? 0 : 1;
}
