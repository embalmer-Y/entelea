/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_REQUEST_BODY_H
#define ENTELEA_REQUEST_BODY_H

#include <entelea/action_envelope.h>

/* 两个外层各自确认版本和编号 2 后，共用相同的四字段请求。 */
entelea_result_t
entelea_request_body_read(const uint8_t *data, size_t size, size_t *offset,
			  struct entelea_action_request *out);

#endif /* ENTELEA_REQUEST_BODY_H */
