#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu

# 与公共合同测试使用同一份已声明的 UCRT64 环境，单独编译本批依赖。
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

out=build/windows-x86_64/ucrt64/app-discovery
mkdir -p "$out"
common=(-std=c11 -Wall -Wextra -Wshadow -Werror -Wconversion -pedantic-errors
	-fshort-enums -Iframework/common/include)
identity=-Iframework/safety-identity/include
delivery=-Iframework/update-delivery/include
app=(-Iframework/app-manager/include -Iframework/action-broker/include)

# 生产代码只使用模块公开头文件。身份和交付各自只依赖 Common。
"$cc" "${common[@]}" -c framework/common/src/time.c -o "$out/time.o"
"$cc" "${common[@]}" -c framework/common/src/digest.c -o "$out/digest.o"
"$cc" "${common[@]}" "$identity" -c framework/safety-identity/src/identity.c \
	-o "$out/identity.o"
"$cc" "${common[@]}" "$delivery" -c framework/update-delivery/src/delivery.c \
	-o "$out/delivery.o"
"$cc" "${common[@]}" "$identity" "$delivery" "${app[@]}" \
	-c framework/app-manager/src/app_discovery.c -o "$out/app_discovery.o"

# 两个单元测试共用固定输入，各自只链接被测模块与时间实现。
tests=("${common[@]}" "$identity" "$delivery" -Itests/support)
"$cc" "${tests[@]}" tests/unit/safety-identity/identity.c \
	"$out/identity.o" "$out/time.o" -o "$out/test-identity.exe"
"$out/test-identity.exe"
echo 'PASS: Trusted caller and credential lifetime'

"$cc" "${tests[@]}" tests/unit/update-delivery/delivery.c \
	"$out/delivery.o" "$out/digest.o" "$out/time.o" -o "$out/test-delivery.exe"
"$out/test-delivery.exe"
echo 'PASS: Offline package qualification and deployment binding'

"$cc" "${tests[@]}" "${app[@]}" tests/integration/app-discovery/discovery.c \
	"$out/app_discovery.o" "$out/identity.o" "$out/delivery.o" \
	"$out/time.o" "$out/digest.o" -o "$out/test-discovery.exe"
"$out/test-discovery.exe"
echo 'PASS: Read-only app registration, discovery and revalidation'
