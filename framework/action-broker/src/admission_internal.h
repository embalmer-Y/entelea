/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ADMISSION_INTERNAL_H
#define ENTELEA_ADMISSION_INTERNAL_H

#include <entelea/broker.h>
#include "call_encode.h"

/* 仅在 Broker 独占区内使用。封装副本与对应摘要在核实后保持不变。 */
entelea_result_t
entelea_admission_store(const struct entelea_journal *journal, size_t index,
			const struct entelea_admission_entry *entry,
			const struct entelea_call_bytes *bytes,
			const uint8_t digest[32], bool *uncertain);

entelea_result_t
entelea_admission_load(const struct entelea_broker_storage *storage,
		       size_t index, struct entelea_admission_entry *out);

#endif /* ENTELEA_ADMISSION_INTERNAL_H */
