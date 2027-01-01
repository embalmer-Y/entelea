/* SPDX-License-Identifier: Apache-2.0 */
#include "connection.h"
#include <security_fixture.h>

bool connect_subject(const struct entelea_identity_channel *connection)
{
	CHECK(setup_security());
	CHECK(!entelea_security_unbind(&service, binding));
	vault.connection = connection;
	CHECK(!entelea_security_bind(&service, connection, &proof, &binding));
	return true;
}

entelea_result_t refresh_subject(const struct entelea_identity_channel *connection,
				 struct entelea_identity_binding *out)
{
	return entelea_security_resolve(&service, connection, binding, out);
}

bool disconnect_subject(void)
{
	CHECK(!entelea_security_unbind(&service, binding));
	CHECK(!entelea_security_close(&service));
	return true;
}
