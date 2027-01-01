#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu

# 从 MSYS2 UCRT64 终端运行。仅使用本套工具链，避免混入其他 GCC。
[[ ${MSYSTEM:-} == UCRT64 ]] || { echo 'Expected MSYS2 UCRT64' >&2; exit 1; }
export PATH=/ucrt64/bin:/usr/bin
unset GCC_EXEC_PREFIX COMPILER_PATH LIBRARY_PATH CPATH C_INCLUDE_PATH
cd "$(dirname "$0")/.."

cc=/ucrt64/bin/gcc
version=$("$cc" -dumpfullversion)
target=$("$cc" -dumpmachine)
echo "$cc $version ($target)"
if [[ $version != 16.2.0 || $target != x86_64-w64-mingw32 ]]; then
	echo 'Expected GCC 16.2.0 for x86_64-w64-mingw32' >&2
	exit 1
fi

out=build/windows-x86_64/ucrt64
mkdir -p "$out"
# 即使编译器压缩枚举，公开的结果字段仍须保留 32 位。
cflags=(-std=c11 -Wall -Wextra -Wshadow -Werror -Wconversion -pedantic-errors
	-fshort-enums -Iframework/common/include)
"$cc" "${cflags[@]}" tests/contract/common/result.c -o "$out/test-result.exe"
"$out/test-result.exe"
echo 'PASS: Common result codes'

"$cc" "${cflags[@]}" tests/contract/common/time.c -o "$out/test-time.exe"
"$out/test-time.exe"
echo 'PASS: Common instant representation'

# 时点表示只需头文件。后续时间相关测试共用同一份时间实现，编译它时
# 只开放 Common 的公开头文件，避免生产代码依赖测试时钟或 Broker。
"$cc" "${cflags[@]}" -c framework/common/src/time.c -o "$out/time.o"
"$cc" "${cflags[@]}" tests/contract/common/clock_read.c "$out/time.o" \
	-o "$out/test-clock-read.exe"
"$out/test-clock-read.exe"
echo 'PASS: Common clock read'

# 只为使用可控时钟的用例开放测试辅助头文件。
"$cc" "${cflags[@]}" -Itests/support tests/contract/common/test_clock.c \
	"$out/time.o" -o "$out/test-clock-control.exe"
"$out/test-clock-control.exe"
echo 'PASS: Controllable test clock'

"$cc" "${cflags[@]}" -Itests/support tests/contract/common/timebase.c \
	"$out/time.o" -o "$out/test-timebase.exe"
"$out/test-timebase.exe"
echo 'PASS: Common timebase validation'

"$cc" "${cflags[@]}" tests/contract/common/instant_compare.c \
	"$out/time.o" -o "$out/test-instant-compare.exe"
"$out/test-instant-compare.exe"
echo 'PASS: Common instant comparison'

"$cc" "${cflags[@]}" tests/contract/common/instant_delta.c \
	"$out/time.o" -o "$out/test-instant-delta.exe"
"$out/test-instant-delta.exe"
echo 'PASS: Common instant deltas in ticks and nanoseconds'

# 跨语言样例由独立的 Python 入口调用。此脚本只需 UCRT64。
for name in bytes digest encoding; do
	"$cc" "${cflags[@]}" -c "framework/common/src/$name.c" \
		-o "$out/$name.o"
done
"$cc" "${cflags[@]}" tests/contract/common/boundaries.c \
	"$out"/{bytes,encoding,digest}.o -o "$out/test-boundaries.exe"
"$out/test-boundaries.exe"
"$cc" "${cflags[@]}" tests/contract/common/projection.c \
	"$out"/{bytes,encoding}.o -o "$out/test-projection.exe"

# 宿主缓冲区只依赖 Common。独立的表示检查仍然只需要头文件。
host_flags=("${cflags[@]}" -Iframework/host/include)
"$cc" "${host_flags[@]}" tests/contract/host/task_buffer.c \
	-o "$out/test-task-buffer.exe"
"$out/test-task-buffer.exe"
echo 'PASS: Host task input and output buffers'

"$cc" "${host_flags[@]}" -c framework/host/src/task_buffer.c \
	-o "$out/task_buffer.o"
"$cc" "${host_flags[@]}" tests/contract/host/task_buffer_write.c \
	"$out/task_buffer.o" "$out/bytes.o" -o "$out/test-task-buffer-write.exe"
"$out/test-task-buffer-write.exe"
echo 'PASS: Host task input length and bounded writes'

# 宿主单元和集成测试需要直接访问私有头文件和可控时钟。
# 时钟、诊断和槽从源码所在目录包含私有接口，只依赖 Common。
"$cc" "${cflags[@]}" -c framework/host/src/host_clock.c \
	-o "$out/host_clock.o"
"$cc" "${cflags[@]}" -iquote framework/host/src -Itests/support \
	tests/unit/host/host_clock.c "$out/host_clock.o" "$out/time.o" \
	-o "$out/test-host-clock.exe"
"$out/test-host-clock.exe"
echo 'PASS: Host clock binding and unbinding'

# 诊断记录由调用方提供。这组单元测试单独检查前两步的逆序清理。
"$cc" "${host_flags[@]}" -c framework/host/src/host_diagnostics.c \
	-o "$out/host_diagnostics.o"
"$cc" "${host_flags[@]}" -iquote framework/host/src -Itests/support \
	tests/unit/host/host_diagnostics.c "$out/host_diagnostics.o" \
	"$out/host_clock.o" "$out/time.o" -o "$out/test-host-diagnostics.exe"
"$out/test-host-diagnostics.exe"
echo 'PASS: Host diagnostic binding, bounded queue and counter limits'

# 槽本身不依赖诊断或时钟。这组单元测试由驱动组合三项资源。
"$cc" "${cflags[@]}" -c framework/host/src/task_slot.c -o "$out/task_slot.o"
"$cc" "${host_flags[@]}" -iquote framework/host/src -Itests/support \
	tests/unit/host/task_slot.c "$out/task_slot.o" \
	"$out/host_diagnostics.o" "$out/host_clock.o" "$out/time.o" \
	-o "$out/test-task-slot.exe"
"$out/test-task-slot.exe"
echo 'PASS: Host task slot initialization and cleanup'

# 集成测试由宿主编排启动和退出。执行端替身只编入测试程序。
"$cc" "${host_flags[@]}" -c framework/host/src/host_lifecycle.c \
	-o "$out/host_lifecycle.o"

# 从这里开始编译 Broker 及其测试。请求表示校验仍只需头文件。
cflags+=(-Iframework/action-broker/include)
"$cc" "${cflags[@]}" \
	tests/contract/action-broker/request.c -o "$out/test-action-request.exe"
"$out/test-action-request.exe"
echo 'PASS: ActionRequest validation'

# 期限判断复用 Common 的时点比较。可控时钟只供测试驱动采样。
"$cc" "${cflags[@]}" -c framework/action-broker/src/action_request.c \
	-o "$out/action_request.o"
"$cc" "${cflags[@]}" -Itests/support \
	tests/contract/action-broker/request_deadline.c \
	"$out/action_request.o" "$out/time.o" \
	-o "$out/test-request-deadline.exe"
"$out/test-request-deadline.exe"
echo 'PASS: ActionRequest deadline check'

# 交接前和等待期间复用 Broker 的期限判断。关闭也会按原标识请求停止。
host_flags+=(-Iframework/action-broker/include)
"$cc" "${host_flags[@]}" -c framework/host/src/host_task.c \
	-o "$out/host_task.o"

# 生命周期与任务管理共用同一份停止实现。测试替身只编入对应测试。
host_objects=("$out/host_task.o" "$out/host_lifecycle.o" "$out/task_slot.o"
	"$out/task_buffer.o" "$out/bytes.o" "$out/host_diagnostics.o" "$out/host_clock.o"
	"$out/action_request.o" "$out/time.o")
"$cc" "${host_flags[@]}" -iquote framework/host/src -Itests/support \
	tests/integration/minimal-host/lifecycle.c "${host_objects[@]}" \
	-o "$out/test-host-lifecycle.exe"
"$out/test-host-lifecycle.exe"
echo 'PASS: Host startup, shutdown and restart'

"$cc" "${host_flags[@]}" -iquote framework/host/src -Itests/support \
	tests/integration/minimal-host/task.c "${host_objects[@]}" \
	-o "$out/test-host-task.exe"
"$out/test-host-task.exe"
echo 'PASS: Host tasks, execution evidence, cross-deadline polls and cleanup'

# 六组封装测试共用一份解码实现，不链接回执或测试时钟。
"$cc" "${cflags[@]}" -c framework/action-broker/src/action_envelope.c \
	-o "$out/action_envelope.o"
"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_request.c \
	"$out/action_envelope.o" -o "$out/test-envelope-request.exe"
"$out/test-envelope-request.exe"
echo 'PASS: ActionEnvelope version and request fields'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_prefix.c \
	"$out/action_envelope.o" -o "$out/test-envelope-prefix.exe"
"$out/test-envelope-prefix.exe"
echo 'PASS: ActionEnvelope byte prefix and request ID'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_target_kind.c \
	"$out/action_envelope.o" -o "$out/test-envelope-target-kind.exe"
"$out/test-envelope-target-kind.exe"
echo 'PASS: ActionEnvelope target kind at request ID offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_deadline.c \
	"$out/action_envelope.o" -o "$out/test-envelope-deadline.exe"
"$out/test-envelope-deadline.exe"
echo 'PASS: ActionEnvelope deadline at target kind offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_idempotent.c \
	"$out/action_envelope.o" -o "$out/test-envelope-idempotent.exe"
"$out/test-envelope-idempotent.exe"
echo 'PASS: ActionEnvelope idempotent flag at deadline offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_decode_request.c \
	"$out/action_envelope.o" -o "$out/test-envelope-decode-request.exe"
"$out/test-envelope-decode-request.exe"
echo 'PASS: ActionEnvelope version and request byte fragment'

# 单字段取值判断保留在头文件中，单独编译验证它不依赖回执实现。
"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_values.c \
	-o "$out/test-receipt-values.exe"
"$out/test-receipt-values.exe"
echo 'PASS: Receipt state and effect values'

# 组合、迁移、内存更新和初始化测试共用同一份回执实现。
"$cc" "${cflags[@]}" -c framework/action-broker/src/action_receipt.c \
	-o "$out/action_receipt.o"
"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_combinations.c \
	"$out/action_receipt.o" -o "$out/test-receipt-combinations.exe"
"$out/test-receipt-combinations.exe"
echo 'PASS: Receipt combinations, validation, transitions and in-memory updates'

"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_init.c \
	"$out/action_receipt.o" -o "$out/test-receipt-init.exe"
"$out/test-receipt-init.exe"
echo 'PASS: Initial action receipt'
