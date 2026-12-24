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
cflags=(-std=c11 -Wall -Wextra -Werror -Wconversion -pedantic-errors
	-fshort-enums -Iframework/common/include)
"$cc" "${cflags[@]}" tests/contract/common/result.c -o "$out/test-result.exe"
"$out/test-result.exe"
echo 'PASS: Common result codes'

"$cc" "${cflags[@]}" tests/contract/common/time.c -o "$out/test-time.exe"
"$out/test-time.exe"
echo 'PASS: Common instant representation'

# 时点表示只需头文件。后面五组共用同一份时间实现，编译它时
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

# 只为 Broker 的测试添加其头文件目录，Common 测试保持独立。
cflags+=(-Iframework/action-broker/include)
"$cc" "${cflags[@]}" \
	tests/contract/action-broker/request.c -o "$out/test-action-request.exe"
"$out/test-action-request.exe"
echo 'PASS: ActionRequest validation'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_request.c \
	-o "$out/test-envelope-request.exe"
"$out/test-envelope-request.exe"
echo 'PASS: ActionEnvelope version and request fields'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_prefix.c \
	-o "$out/test-envelope-prefix.exe"
"$out/test-envelope-prefix.exe"
echo 'PASS: ActionEnvelope byte prefix and request ID'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_target_kind.c \
	-o "$out/test-envelope-target-kind.exe"
"$out/test-envelope-target-kind.exe"
echo 'PASS: ActionEnvelope target kind at request ID offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_deadline.c \
	-o "$out/test-envelope-deadline.exe"
"$out/test-envelope-deadline.exe"
echo 'PASS: ActionEnvelope deadline at target kind offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_idempotent.c \
	-o "$out/test-envelope-idempotent.exe"
"$out/test-envelope-idempotent.exe"
echo 'PASS: ActionEnvelope idempotent flag at deadline offset'

"$cc" "${cflags[@]}" tests/contract/action-broker/envelope_decode_request.c \
	-o "$out/test-envelope-decode-request.exe"
"$out/test-envelope-decode-request.exe"
echo 'PASS: ActionEnvelope version and request byte fragment'

"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_values.c \
	-o "$out/test-receipt-values.exe"
"$out/test-receipt-values.exe"
echo 'PASS: Receipt state and effect values'

"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_combinations.c \
	-o "$out/test-receipt-combinations.exe"
"$out/test-receipt-combinations.exe"
echo 'PASS: Receipt combinations, validation, transitions and in-memory updates'

"$cc" "${cflags[@]}" tests/contract/action-broker/receipt_init.c \
	-o "$out/test-receipt-init.exe"
"$out/test-receipt-init.exe"
echo 'PASS: Initial action receipt'
