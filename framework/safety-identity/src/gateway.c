/* SPDX-License-Identifier: Apache-2.0 */
#include "safety_internal.h"

static struct safety_entry *lookup(struct entelea_safety *plane,
				   struct entelea_guard_ref ref)
{
	struct safety_store *store = plane->config.store;
	size_t i;

	if (!store)
		return NULL;
	for (i = 0; i < GUARD_SLOTS; i++)
		if (guard_equal(store->entries[i].saved.ref, ref))
			return &store->entries[i];
	return NULL;
}

/* 按实际工具、材料与目标识别作业，省略 work 不能免除许可。 */
static entelea_result_t check_permit(const struct entelea_safety_config *config,
				      const struct safety_entry *entry,
				      const struct safety_facts *facts)
{
	const struct entelea_broker_proposal *proposal = &entry->saved.proposal;
	const struct entelea_safety_command *command = &entry->record.command;
	const struct safety_permit *permit = &facts->permit;

	if (!facts->work_required && !facts->ambiguous && !command->replicate &&
	    !command->step && !command->material &&
	    !proposal->work && !(proposal->flags & ENTELEA_OP_WORK))
		return ENTELEA_OK;
	if (!permit->order || !permit->permit ||
	    permit->permit != proposal->permit ||
	    !permit->work || permit->work != proposal->work ||
	    !permit->step || permit->step != command->step ||
	    !permit->approval || permit->approval != proposal->approval ||
	    permit->device != config->device || !permit->cell ||
	    permit->cell != config->cell || permit->zone != command->zone ||
	    permit->operation != proposal->target.operation ||
	    permit->tool != command->tool ||
	    permit->target != command->target ||
	    !permit->material || permit->material != command->material ||
	    !memcmp(permit->artifact, (uint8_t[32]){ 0 }, 32) ||
	    memcmp(permit->artifact, command->artifact, 32))
		return ENTELEA_E_PERM;
	if (permit->expires <= facts->input.now.ticks ||
	    permit->revocation != facts->owner.revocation_epoch)
		return ENTELEA_E_STALE;
	if (command->value < permit->minimum ||
	    command->value > permit->maximum ||
	    command->energy > permit->energy ||
	    command->units > permit->units ||
	    (permit->attendance && !permit->present) ||
	    (command->replicate && !permit->replication))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

static entelea_result_t check_limits(const struct entelea_safety_config *config,
				      const struct safety_entry *entry,
				      const struct safety_facts *facts)
{
	const struct entelea_safety_command *command = &entry->record.command;
	const struct entelea_cost *budget = &entry->saved.proposal.budget;
	uint64_t now = facts->input.now.ticks;
	int64_t change = (int64_t)command->value - facts->previous;
	uint64_t distance = (uint64_t)(change < 0 ? -change : change);
	uint64_t elapsed;

	if (command->value < config->minimum ||
	    command->value > config->maximum ||
	    command->value < facts->minimum ||
	    command->value > facts->maximum ||
	    command->units > facts->units || command->energy > facts->energy ||
	    command->units > budget->value[ENTELEA_COST_UNITS] ||
	    command->energy > budget->value[ENTELEA_COST_ENERGY])
		return ENTELEA_E_PERM;
	if (facts->previous_at > now)
		return ENTELEA_E_STALE;
	elapsed = now - facts->previous_at;
	/* 等价于 distance <= elapsed * rate，不对极长间隔做溢出乘法。 */
	if (distance && (!elapsed || (distance - 1) / elapsed >= config->rate))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

static entelea_result_t check_prediction(const struct safety_entry *entry,
					  const struct safety_facts *facts)
{
	const struct entelea_broker_proposal *proposal = &entry->saved.proposal;
	const struct entelea_safety_command *command = &entry->record.command;

	if (memcmp(command->digest, entry->saved.command, 32) ||
	    memcmp(command->digest, facts->digest, 32) ||
	    !memcmp(command->digest, (uint8_t[32]){ 0 }, 32))
		return ENTELEA_E_INVALID_SIG;
	if (!proposal->observation || !command->window ||
	    command->window != facts->window ||
	    command->tolerance != facts->tolerance)
		return ENTELEA_E_PERM;
	if (!proposal->prediction) {
		if (facts->prediction_required || !facts->missing_reason ||
		    (proposal->flags & ENTELEA_OP_PREDICTION))
			return ENTELEA_E_PERM;
	} else if (proposal->prediction != facts->prediction ||
		   memcmp(command->digest, facts->predicted, 32)) {
		/* 限幅改变动作后，不得用未限幅时的预测继续执行。 */
		return ENTELEA_E_STALE;
	}
	return ENTELEA_OK;
}

/* 准备与提交重用完全相同的复核，不能在第二次沿用第一次的 facts。 */
static entelea_result_t review(struct entelea_safety *plane,
				const struct safety_entry *entry,
				struct safety_facts *facts)
{
	const struct entelea_safety_config *config = &plane->config;
	const struct entelea_safety_command *command = &entry->record.command;
	struct entelea_broker_job job = guard_restore(&entry->saved);
	const struct entelea_broker_proposal *proposal = job.proposal;
	entelea_instant_t deadline = proposal->request.deadline;
	uint64_t epoch = entry->record.epoch;
	entelea_result_t rc;

	if (!epoch || epoch != atomic_load(&plane->gate))
		return ENTELEA_E_STATE;
	rc = guard_status(config->facts(config->context, &job, command, facts));
	if (rc)
		return rc;
	if (facts->cancelled)
		return ENTELEA_E_CANCELLED;
	if (!facts->authorized || !facts->delegated || facts->shadow ||
	    !facts->fence || !facts->stop_ready ||
	    proposal->approval != facts->approval ||
	    proposal->permit != facts->permission ||
	    proposal->observation != facts->observation ||
	    facts->experiment != config->experiment ||
	    !guard_owner_equal(&facts->owner, job.owner) ||
	    command->zone != config->zone || command->zone != facts->zone ||
	    command->zone != proposal->scope.zone ||
	    command->tool != facts->tool || command->target != facts->target)
		return ENTELEA_E_PERM;
	if (facts->revoked || facts->revision != job.revision ||
	    facts->profile != proposal->profile ||
	    facts->epoch != proposal->epoch ||
	    command->mapping != facts->mapping)
		return ENTELEA_E_STALE;
	rc = guard_sample(&config->store->clock, facts->input.now,
			  &facts->input.basis);
	if (rc)
		return rc;
	if (deadline.clock_id && deadline.clock_id != facts->input.now.clock_id)
		return ENTELEA_E_INVALID;
	if (deadline.clock_id && facts->input.now.ticks >= deadline.ticks)
		return ENTELEA_E_TIMEOUT;
	if (facts->input.now.ticks >= facts->expires)
		return ENTELEA_E_STALE;
	rc = check_permit(config, entry, facts);
	if (!rc)
		rc = safety_input_valid(config, &facts->input);
	if (!rc)
		rc = check_limits(config, entry, facts);
	if (!rc)
		rc = check_prediction(entry, facts);
	if (!rc && epoch != atomic_load(&plane->gate))
		rc = ENTELEA_E_STATE;
	return rc;
}

/*
 * 同一工作单的多个步骤可能由不同 App、不同请求占用。只核对当前
 * 单步的剩余量会造成重复预留，故还在通道内按原工作单累计。
 * 跨通道总量由受保护执行端在最终交接时按同一修订号扣减。
 */
static struct safety_usage *find_usage(struct safety_store *store, uint64_t order)
{
	struct safety_usage *available = NULL;
	size_t i;

	for (i = 0; i < GUARD_HISTORY; i++) {
		struct safety_usage *usage = &store->usage[i];

		if (usage->order == order)
			return usage;
		if (!usage->order)
			available = usage;
	}
	return available;
}

static bool fits(uint64_t used, uint64_t required, uint64_t limit)
{
	return used <= limit && required <= limit - used;
}

entelea_result_t
entelea_safety_prepare(struct entelea_safety *plane,
		       const struct entelea_broker_job *job,
		       const struct entelea_safety_command *command,
		       struct entelea_guard_ref *out)
{
	const struct entelea_safety_config *config;
	struct safety_store *store;
	struct safety_entry candidate = { 0 }, *slot = NULL;
	struct safety_usage *usage = NULL;
	struct safety_facts facts = { 0 };
	entelea_result_t rc;
	size_t i;

	if (!plane || !job || !command || !out || !command->units ||
	    !command->tool || !command->target || !command->mapping)
		return ENTELEA_E_INVALID;
	config = &plane->config;
	store = config->store;
	if (!store || command->channel != config->channel)
		return ENTELEA_E_PERM;
	rc = guard_capture(job, config->device, config->channel, &candidate.saved);
	if (rc)
		return rc;
	if (!(job->proposal->flags & ENTELEA_OP_PHYSICAL) ||
	    job->proposal->effect != 2)
		return ENTELEA_E_PERM;
	candidate.record.command = *command;
	candidate.record.epoch = atomic_load(&plane->gate);
	rc = review(plane, &candidate, &facts);
	if (rc)
		return rc;
	for (i = 0; i < config->slots; i++) {
		struct guard_job *other = &store->entries[i].saved;

		if (!other->outcome)
			slot = &store->entries[i];
		/* 未决写入可能已改变实际位置，无法安全推算下一步变化率。 */
		if (other->outcome == ENTELEA_GUARD_UNCERTAIN ||
		    (other->outcome &&
		     guard_action_equal(other->ref.action, job->ref)))
			return ENTELEA_E_BUSY;
	}
	if (!slot)
		return ENTELEA_E_NOMEM;
	/* 同一通道所有子请求共享硬上限，不因拆成多次准备而重置。 */
	if (!fits(store->units, command->units, config->units) ||
	    !fits(store->energy, command->energy, config->energy))
		return ENTELEA_E_PERM;
	if (command->step) {
		candidate.order = facts.permit.order;
		usage = find_usage(store, candidate.order);
		if (!usage)
			return ENTELEA_E_NOMEM;
		if (!fits(usage->units, command->units, facts.permit.total_units) ||
		    !fits(usage->energy, command->energy, facts.permit.total_energy))
			return ENTELEA_E_PERM;
	}
	rc = guard_reserve(&store->history, &candidate.saved);
	if (rc)
		return rc;
	if (usage) {
		usage->order = candidate.order;
		usage->energy += command->energy;
		usage->units += command->units;
	}
	store->units += command->units;
	store->energy += command->energy;
	candidate.record.ref = candidate.saved.ref;
	candidate.record.result = ENTELEA_PENDING;
	*slot = candidate;
	*out = slot->saved.ref;
	return ENTELEA_OK;
}

static void deny(struct safety_entry *entry, entelea_result_t reason)
{
	entry->saved.outcome = ENTELEA_GUARD_DENIED;
	entry->record.result = reason;
}

bool safety_can_write(const atomic_uint_fast64_t *gate,
		      const struct entelea_safety_record *record,
		      const struct safety_facts *facts, uint64_t fence,
		      const struct safety_input *current)
{
	/* 同号同刻度也可能属于新的时钟起点或频率。交接时核对当前映射。 */
	if (entelea_instant_check_timebase(current->now, &facts->input.basis,
					    &current->basis))
		return false;
	return fence && facts->fence == fence && record->epoch &&
	       current->now.clock_id == record->at.clock_id &&
	       current->now.ticks == record->at.ticks &&
	       atomic_load(gate) == record->epoch;
}

entelea_result_t entelea_safety_commit(struct entelea_safety *plane,
				       struct entelea_guard_ref ref)
{
	const struct entelea_safety_config *config;
	struct safety_entry *entry;
	struct safety_facts facts = { 0 };
	uint64_t submission = 0;
	entelea_result_t rc;
	size_t i;

	if (!plane || !ref.serial)
		return ENTELEA_E_INVALID;
	entry = lookup(plane, ref);
	if (!entry)
		return ENTELEA_E_STALE;
	if (entry->saved.outcome != ENTELEA_GUARD_READY)
		return entry->record.result;
	config = &plane->config;
	/* 另一个已经准备好的请求也必须等待前一笔不明交付完成对账。 */
	for (i = 0; i < GUARD_SLOTS; i++)
		if (config->store->entries[i].saved.outcome ==
		    ENTELEA_GUARD_UNCERTAIN)
			return ENTELEA_E_BUSY;
	rc = review(plane, entry, &facts);
	if (rc) {
		deny(entry, rc);
		return rc;
	}

	/* 工作单号或总额收紧后，不能把准备阶段的预留移到另一工作单。 */
	if (entry->order) {
		struct safety_usage *usage = find_usage(config->store, entry->order);

		if (!usage || usage->order != entry->order ||
		    facts.permit.order != entry->order ||
		    usage->units > facts.permit.total_units ||
		    usage->energy > facts.permit.total_energy) {
			deny(entry, ENTELEA_E_STALE);
			return ENTELEA_E_STALE;
		}
	}

	/* 先冻结。提交端核对最新锁存及 facts 的修订号后才能交给驱动。 */
	entry->saved.outcome = ENTELEA_GUARD_UNCERTAIN;
	entry->record.at = facts.input.now;
	entry->record.result = ENTELEA_E_IO;
	rc = guard_status(config->submit(config->context, &plane->gate,
					 &entry->record, &facts, &submission));
	if (!rc && (!submission || (entry->saved.item.submission &&
				    submission != entry->saved.item.submission)))
		rc = ENTELEA_E_STATE;
	if (!rc) {
		entry->record.submission = submission;
		entry->saved.outcome = ENTELEA_GUARD_SENT;
	} else if (rc == ENTELEA_E_NOT_SENT) {
		deny(entry, rc);
	}
	entry->record.result = rc;
	return rc;
}

entelea_result_t entelea_safety_cancel(struct entelea_safety *plane,
				       struct entelea_guard_ref ref)
{
	struct safety_entry *entry;
	entelea_result_t rc;

	if (!plane || !ref.serial)
		return ENTELEA_E_INVALID;
	entry = lookup(plane, ref);
	if (!entry)
		return ENTELEA_E_STALE;
	guard_cancel(&plane->config.store->history, ref.action);
	entry->record.cancelled = true;
	if (entry->saved.outcome == ENTELEA_GUARD_READY)
		deny(entry, ENTELEA_E_CANCELLED);
	if (entry->saved.outcome == ENTELEA_GUARD_DENIED ||
	    entry->record.stop_requested)
		return ENTELEA_OK;
	rc = guard_status(plane->config.interrupt(plane->config.context, ref));
	if (!rc)
		entry->record.stop_requested = true;
	return rc;
}

entelea_result_t entelea_safety_query(struct entelea_safety *plane,
				      struct entelea_guard_ref ref,
				      struct entelea_safety_record *out)
{
	struct safety_entry *entry;

	if (!plane || !ref.serial || !out)
		return ENTELEA_E_INVALID;
	entry = lookup(plane, ref);
	if (!entry)
		return ENTELEA_E_STALE;
	*out = entry->record;
	out->outcome = entry->saved.outcome;
	return ENTELEA_OK;
}

entelea_result_t
entelea_safety_reconcile(struct entelea_safety *plane,
			 struct entelea_guard_ref ref,
			 const struct entelea_guard_evidence *evidence)
{
	struct safety_store *store;
	struct safety_entry *entry;
	entelea_result_t rc;

	if (!plane || !ref.serial || !evidence)
		return ENTELEA_E_INVALID;
	entry = lookup(plane, ref);
	if (!entry)
		return ENTELEA_E_STALE;
	rc = guard_finish(&entry->saved, evidence);
	if (!rc)
		rc = guard_status(plane->config.proof(plane->config.context,
						      evidence));
	if (rc)
		return rc;
	store = plane->config.store;
	if (evidence->outcome == ENTELEA_GUARD_DENIED) {
		if (store->units < entry->record.command.units ||
		    store->energy < entry->record.command.energy)
			return ENTELEA_E_CORRUPT;
		if (entry->order) {
			struct safety_usage *usage = find_usage(store, entry->order);

			if (!usage || usage->order != entry->order ||
			    usage->units < entry->record.command.units ||
			    usage->energy < entry->record.command.energy)
				return ENTELEA_E_CORRUPT;
			usage->units -= entry->record.command.units;
			usage->energy -= entry->record.command.energy;
			if (!usage->units)
				usage->order = 0;
		}
		store->units -= entry->record.command.units;
		store->energy -= entry->record.command.energy;
	}
	*entry = (struct safety_entry){ 0 };
	return ENTELEA_OK;
}
