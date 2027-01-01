/* SPDX-License-Identifier: Apache-2.0 */
#include "host_clock.h"
#include <admission_fixture.h>

#include <entelea/bytes.h>

/* 来源与传给领域的时基快照分开保存，便于在绑定后模拟换代。 */
static entelea_result_t sample(void *context, entelea_instant_t *out)
{
	*out = *(const entelea_instant_t *)context;
	return ENTELEA_OK;
}

static bool decisions(entelea_instant_t now,
		      const struct entelea_timebase *current,
		      entelea_result_t deadline, entelea_result_t credential)
{
	struct entelea_identity_channel channel = {
		.authenticated = observer_client,
		.expires = boundary,
		.timebase = mapping,
	};
	struct entelea_identity_binding binding = {
		.channel = &channel,
		.principal = observer_client,
	};
	struct entelea_delivery_qualification qualification = {
		.package = observer_package,
		.granted = true,
		.expires = boundary,
		.timebase = mapping,
	};
	struct entelea_principal principal = { .subject_id = 999 };

	CHECK(entelea_action_deadline_check(boundary, &mapping, now, current,
					     current) == deadline);
	CHECK(entelea_identity_resolve(&channel, &binding, now, current,
				       &principal) == credential);
	CHECK(principal.subject_id == (credential ? 999 : 31));
	CHECK(entelea_delivery_check_qualification(&observer_package,
						    &qualification, now,
						    current) == credential);
	return true;
}

static bool shared_clock(void)
{
	struct entelea_host_clock clock = { 0 };
	struct entelea_timebase current = mapping;
	entelea_instant_t now = before;
	entelea_clock_t source = { &now, sample };
	entelea_instant_t next;

	CHECK(!entelea_host_clock_bind(&clock, &source, &current));
	CHECK(decisions(clock.sample, &current, ENTELEA_OK, ENTELEA_OK));
	now = boundary;
	CHECK(!entelea_clock_read(&clock.source, &next));
	CHECK(!entelea_clock_check_progress(clock.sample, &clock.timebase,
					    next, &current));
	/* 同一刻度，动作耗尽期限，通道和资格则已失效。 */
	CHECK(decisions(next, &current, ENTELEA_E_TIMEOUT, ENTELEA_E_STALE));
	current.epoch++;
	CHECK(entelea_clock_check_progress(clock.sample, &clock.timebase,
					   next, &current) == ENTELEA_E_STALE);
	CHECK(decisions(next, &current, ENTELEA_E_STALE, ENTELEA_E_STALE));
	current = mapping;
	current.ticks_per_second++;
	CHECK(decisions(next, &current, ENTELEA_E_STALE, ENTELEA_E_STALE));
	current = mapping;
	current.clock_id++;
	CHECK(decisions(next, &current, ENTELEA_E_INVALID, ENTELEA_E_INVALID));
	CHECK(decisions(next, NULL, ENTELEA_E_UNAVAILABLE,
			ENTELEA_E_UNAVAILABLE));
	CHECK(!entelea_host_clock_unbind(&clock));
	return true;
}

/* 同样的最后一个字节发生变化，安装资格和介质完整性各自裁决。 */
static bool shared_digest(void)
{
	struct entelea_delivery_qualification qualification = {
		.package = observer_package,
		.granted = true,
		.expires = boundary,
		.timebase = mapping,
	};
	struct entelea_delivery_package pkg = observer_package;
	struct test_medium medium = { 0 };
	struct entelea_journal journal = test_journal(&medium);
	struct entelea_journal_record record = {
		.data = "slip-observer-test",
		.size = sizeof("slip-observer-test") - 1,
	};
	struct entelea_journal_record out = { .size = 19 };
	uint8_t *seal = medium.copies[0][0].data + record.size;
	bool uncertain;

	CHECK(!entelea_journal_append(&journal, 0, &record, 1, &uncertain));
	CHECK(!uncertain && !memcmp(seal, pkg.archive.bytes, 32));
	CHECK(!entelea_delivery_check_qualification(&pkg,
						    &qualification, before,
						    &mapping));
	seal[31] ^= 1;
	memcpy(pkg.archive.bytes, seal, 32);
	CHECK(entelea_delivery_check_qualification(&pkg, &qualification, before,
						   &mapping) ==
	      ENTELEA_E_INVALID_SIG);
	CHECK(entelea_journal_read(&journal, 0, &out) == ENTELEA_E_CORRUPT);
	CHECK(out.size == 19);
	return true;
}

/**
 * struct lease - 测试端口接管的一块输入存储
 * @owned: 成功时转入的独占缓冲，归还后清空。
 * @retained: 执行方直到确认前仍可能读取的子视图。
 * @releases: 独立记录归还次数，发现重复确认导致的二次释放。
 */
struct lease {
	struct entelea_buffer owned;
	struct entelea_bytes retained;
	unsigned int releases;
};

/* 示例需要前两字节。先借用完整范围，成功后才交接底层存储。 */
static entelea_result_t take(struct lease *port, struct entelea_buffer *sender)
{
	struct entelea_bytes input = { sender->data, sender->capacity };
	size_t pos = 0;
	entelea_result_t rc;

	if (port->owned.data)
		return ENTELEA_E_BUSY;
	rc = entelea_bytes_read(input, 2, &pos, &port->retained);
	if (rc)
		return rc;
	port->owned = *sender;
	*sender = (struct entelea_buffer){ 0 };
	return ENTELEA_OK;
}

/* 模拟放回固定池。归还前先结束借用，重复确认不能重新回收。 */
static void release(struct lease *port)
{
	if (!port->owned.data)
		return;
	port->retained = (struct entelea_bytes){ 0 };
	port->owned = (struct entelea_buffer){ 0 };
	port->releases++;
}

static bool ownership(void)
{
	uint8_t first_bytes[] = { 1, 2 }, second_bytes[] = { 3, 4 };
	struct entelea_buffer first = { first_bytes, 1 },
		second = { second_bytes, 2 };
	struct lease port = { 0 };

	CHECK(take(&port, &first) == ENTELEA_E_RANGE);
	CHECK(first.data == first_bytes && !port.owned.data &&
	      !port.retained.data);
	first.capacity = 2;
	CHECK(!take(&port, &first) && !first.data && !first.capacity);
	CHECK(take(&port, &second) == ENTELEA_E_BUSY &&
	      second.data == second_bytes);
	CHECK(!port.releases && port.retained.data[1] == 2);
	release(&port);
	release(&port);
	CHECK(!port.retained.data && !port.owned.data && port.releases == 1);
	CHECK(!take(&port, &second) && port.retained.data[1] == 4);
	release(&port);
	CHECK(port.releases == 2);
	return true;
}

int main(void)
{
	if (!shared_clock() || !shared_digest() || !ownership())
		return 1;
	puts("PASS: Common timebase, digest and ownership across consumers");
	return 0;
}
