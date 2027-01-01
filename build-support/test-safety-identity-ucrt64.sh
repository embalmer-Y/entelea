#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu

# 独立保护测试只链接 Common、请求表示及本模块，不启动 Broker 或宿主。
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
out=build/windows-x86_64/ucrt64/safety-identity
mkdir -p "$out"
flags=(-std=c11 -Wall -Wextra -Wshadow -Werror -Wconversion -pedantic-errors
	-fshort-enums -Iframework/common/include -Iframework/action-broker/include
	-Iframework/safety-identity/include)
objects=()
for source in framework/common/src/time.c framework/action-broker/src/action_request.c \
	framework/safety-identity/src/*.c; do
	name=${source##*/}
	object=$out/${name%.c}.o
	"$cc" "${flags[@]}" -c "$source" -o "$object"
	objects+=("$object")
done

for suite in security protection gateway; do
	exe=$out/$suite.exe
	"$cc" "${flags[@]}" -Iframework/update-delivery/include -Itests/support \
		-iquote framework/safety-identity/src tests/support/sha256_ucrt64.c \
		"tests/unit/safety-identity/$suite.c" "${objects[@]}" -lbcrypt -o "$exe"
	"$exe"
done
