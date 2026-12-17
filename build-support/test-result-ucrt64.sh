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
echo 'PASS: Common V1 result codes'

"$cc" "${cflags[@]}" tests/contract/common/time.c -o "$out/test-time.exe"
"$out/test-time.exe"
echo 'PASS: Common V1 instant representation'

# 只有 Broker 测试需要动作请求头文件，Common 保持单向依赖边界。
"$cc" "${cflags[@]}" -Iframework/action-broker/include \
	tests/contract/action-broker/request.c -o "$out/test-action-request.exe"
"$out/test-action-request.exe"
echo 'PASS: ActionRequestV1 validation'
