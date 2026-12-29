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

void entelea_call_encode(const struct entelea_action_envelope *call,
			 struct entelea_call_bytes *out);

#endif /* ENTELEA_CALL_ENCODE_H */
