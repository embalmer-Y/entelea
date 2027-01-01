/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_REQUEST_BODY_H
#define ENTELEA_REQUEST_BODY_H

#include <entelea/action_envelope.h>

/*
 * 外层已核对版本和编号 2，offset 指向请求映射头。以整个 data 为基准
 * 逐字段推进，成功才同时发布请求副本和下一偏移。尾随字段由外层检查。
 * 空参数、截断或非法字段返回 E_INVALID，失败保留 out 和 offset。
 */
entelea_result_t
entelea_request_body_read(const uint8_t *data, size_t size, size_t *offset,
			  struct entelea_action_request *out);

#endif /* ENTELEA_REQUEST_BODY_H */
