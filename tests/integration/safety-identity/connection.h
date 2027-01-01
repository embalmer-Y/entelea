/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_CONNECTION_H
#define ENTELEA_TEST_CONNECTION_H

#include <entelea/identity.h>

/* 测试装配的通道由宿主保管，刷新结果只在当前复核中使用。 */
bool connect_subject(const struct entelea_identity_channel *connection);
entelea_result_t refresh_subject(const struct entelea_identity_channel *connection,
				 struct entelea_identity_binding *out);
bool disconnect_subject(void);

#endif /* ENTELEA_TEST_CONNECTION_H */
