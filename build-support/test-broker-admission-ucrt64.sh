#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu

# 本入口独立构建。只把测试所需的 SHA-256 服务接到 Windows CNG。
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

out=build/windows-x86_64/ucrt64/broker-admission
mkdir -p "$out"
flags=(-std=c11 -Wall -Wextra -Wshadow -Werror -Wconversion -pedantic-errors
	-fshort-enums -Iframework/common/include)
identity=-Iframework/safety-identity/include
delivery=-Iframework/update-delivery/include
storage=-Iframework/storage-memory/include
audit=-Iframework/observability/include
action=-Iframework/action-broker/include
app=("$identity" "$delivery" "$action" -Iframework/app-manager/include)
broker=("${app[@]}" "$storage" "$audit")

compile_module() {
	local source=$1
	shift
	local name=${source##*/}
	"$cc" "${flags[@]}" "$@" -c "$source" -o "$out/${name%.c}.o"
}

# 生产源码不能访问测试夹具或注入故障的后端。
for name in time bytes encoding digest; do
	compile_module "framework/common/src/$name.c"
done
compile_module framework/safety-identity/src/identity.c "$identity"
compile_module framework/update-delivery/src/delivery.c "$delivery"
compile_module framework/app-manager/src/app_discovery.c "${app[@]}"
compile_module framework/storage-memory/src/journal.c "$storage"
compile_module framework/observability/src/admission_audit.c "$audit"
for name in action_request action_receipt action_envelope action_call call_encode; do
	compile_module "framework/action-broker/src/$name.c" "$action"
done
lifecycle=(proposal authorization submission action_ledger execution evidence)
objects=()
for name in "${lifecycle[@]}"; do
	objects+=("$out/$name.o")
done
for name in broker admission_record "${lifecycle[@]}"; do
	compile_module "framework/action-broker/src/$name.c" "${broker[@]}"
done
compile_module framework/host/src/host_diagnostics.c -Iframework/host/include
compile_module framework/host/src/host_clock.c

test_flags=("${broker[@]}" -Itests/support)
compile_module tests/support/sha256_ucrt64.c "${test_flags[@]}"
compile_module tests/support/admission_store.c "${test_flags[@]}"
calls=("$out"/{action_call,action_envelope,call_encode}.o)
journal=("$out"/{journal,admission_store,admission_audit}.o
	"$out"/{bytes,encoding,digest}.o)
"$cc" "${flags[@]}" "${test_flags[@]}" -iquote framework/action-broker/src \
	tests/contract/action-broker/action_call.c "${calls[@]}" \
	"$out/sha256_ucrt64.o" -lbcrypt -o "$out/test-call.exe"
"$out/test-call.exe"
echo 'PASS: Full read-only envelope and canonical bytes'

"$cc" "${flags[@]}" "${test_flags[@]}" tests/unit/storage-memory/journal.c \
	"${journal[@]}" "$out/sha256_ucrt64.o" -lbcrypt -o "$out/test-journal.exe"
"$out/test-journal.exe"
echo 'PASS: Mirrored journal, critical audit and commit boundary'

"$cc" "${flags[@]}" "${test_flags[@]}" -Iframework/host/include \
	-iquote framework/host/src tests/integration/broker-admission/admission.c "${calls[@]}" \
	"${journal[@]}" "$out"/{identity,delivery,app_discovery,time}.o \
	"$out"/{action_request,action_receipt,admission_record,broker}.o \
	"${objects[@]}" "$out"/{sha256_ucrt64,host_diagnostics}.o -lbcrypt \
	-o "$out/test-admission.exe"
"$out/test-admission.exe"
echo 'PASS: Admission, replay, faults, recovery and 32 two-thread races'

# 对同一时点与相同摘要，分别核对公共表示及领域返回码。
"$cc" "${flags[@]}" "${test_flags[@]}" -iquote framework/host/src \
	tests/integration/common/consumers.c "${journal[@]}" \
	"$out"/{time,host_clock,identity,delivery,action_request,sha256_ucrt64}.o \
	-lbcrypt -o "$out/test-consumers.exe"
"$out/test-consumers.exe"

# 新模块仍链接同一份生产对象。测试可读取模块内部的规范编码器。
for suite in contract/action-broker/proposal \
	integration/action-broker/lifecycle integration/action-broker/round; do
	test_exe="$out/test-${suite##*/}.exe"
	"$cc" "${flags[@]}" "${test_flags[@]}" -iquote framework/action-broker/src \
		"tests/$suite.c" "${calls[@]}" "${journal[@]}" "${objects[@]}" \
		"$out"/{identity,delivery,app_discovery,time,action_request}.o \
		"$out"/{action_receipt,admission_record,broker,sha256_ucrt64}.o \
		-lbcrypt -o "$test_exe"
	"$test_exe"
done

# 宿主与 Broker 复用同一组生产对象和测试介质。Windows 线程只用于测试。
host=(-Iframework/host/include -iquote framework/host/src)
host_objects=("$out"/{host_clock,host_diagnostics}.o)
for name in task_buffer task_slot host_lifecycle host_task runtime runtime_slots \
	runtime_local runtime_broker; do
	compile_module "framework/host/src/$name.c" "${broker[@]}" "${host[@]}"
	host_objects+=("$out/$name.o")
done
for suite in local actions parallel; do
	test_exe="$out/test-host-$suite.exe"
	"$cc" "${flags[@]}" "${test_flags[@]}" "${host[@]}" \
		-iquote framework/action-broker/src \
		"tests/integration/host/$suite.c" "${host_objects[@]}" \
		"${calls[@]}" "${journal[@]}" "${objects[@]}" \
		"$out"/{identity,delivery,app_discovery,time,action_request}.o \
		"$out"/{action_receipt,admission_record,broker,sha256_ucrt64}.o \
		-lbcrypt -o "$test_exe"
	"$test_exe"
done

# 受管 App 复用实际宿主、Broker 与账本，仅后端证据使用测试替身。
app_objects=()
for name in app_manager app_catalog app_dependencies app_delegation \
	app_admission app_execution app_events; do
	compile_module "framework/app-manager/src/$name.c" "${broker[@]}"
	app_objects+=("$out/$name.o")
done
for suite in managed catalog cooperation; do
	test_exe="$out/test-app-$suite.exe"
	"$cc" "${flags[@]}" "${test_flags[@]}" "${host[@]}" \
		-iquote framework/action-broker/src -iquote framework/app-manager/src \
		-iquote tests/integration/host "tests/integration/app-manager/$suite.c" \
		"${host_objects[@]}" "${app_objects[@]}" "${calls[@]}" \
		"${journal[@]}" "${objects[@]}" \
		"$out"/{identity,delivery,app_discovery,time,action_request}.o \
		"$out"/{action_receipt,admission_record,broker,sha256_ucrt64}.o \
		-lbcrypt -o "$test_exe"
	"$test_exe"
done

# 安全网关联调与原受管 App 回归使用同一套宿主和 Broker 生产对象。
guard_objects=()
for name in guard binding security signature protection gateway; do
	compile_module "framework/safety-identity/src/$name.c" "$identity" "$action"
	guard_objects+=("$out/$name.o")
done
"$cc" "${flags[@]}" "${test_flags[@]}" "${host[@]}" \
	-iquote framework/action-broker/src -iquote framework/app-manager/src \
	-iquote framework/safety-identity/src -iquote tests/integration/host \
	-iquote tests/integration/app-manager tests/integration/safety-identity/{managed,connection}.c \
	"${host_objects[@]}" "${app_objects[@]}" "${calls[@]}" "${journal[@]}" \
	"${objects[@]}" "${guard_objects[@]}" \
	"$out"/{identity,delivery,app_discovery,time,action_request}.o \
	"$out"/{action_receipt,admission_record,broker,sha256_ucrt64}.o \
	-lbcrypt -o "$out/test-managed-output.exe"
"$out/test-managed-output.exe"
