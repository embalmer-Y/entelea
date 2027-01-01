/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_CALL_ENCODE_H
#define ENTELEA_CALL_ENCODE_H

#include <entelea/action_envelope.h>

/*
 * 固定字段按值写出，即使是待核对的重投对象也不依赖外部长度。
 * 规范字节只用于比较或计算摘要，写入账本前另行核实结构与授权。
 */
struct entelea_call_bytes {
	size_t size;
	uint8_t data[ENTELEA_CALL_MAX_BYTES];
};

/*
 * 只写请求映射，省略外层键和格式号。两种完整格式共用这一段，
 * 避免相同请求在不同版本中出现两种不同的摘要输入。
 */
void entelea_call_encode_request(struct entelea_call_bytes *out,
				 const struct entelea_action_request *request);

/*
 * 写出完整只读调用，覆盖 out 先前内容。此步骤只确定字段顺序
 * 和表示，调用者还须单独验证语义、摘要与许可。
 */
void entelea_call_encode(const struct entelea_action_envelope *envelope,
			 struct entelea_call_bytes *out);

#endif /* ENTELEA_CALL_ENCODE_H */
