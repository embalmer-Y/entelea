#!/usr/bin/env python3
"""Entelea Forge 的受限 DeepSeek harness。

凭据可由 ``DEEPSEEK_API_KEY`` 提供，或从仓库外
``/home/emb/project/.cloud-credentials.json`` 的 ``deepseek_api_key`` 读取。
代码不读取旧 OpenHands/通用 LLM 凭据，也不打印或落盘密钥。

预算硬闸：
- 运行前解析工厂台账；缺失、损坏、耗尽或预计超额均拒绝运行；
- 每轮上限为 ``--max-output-tokens``，模型用量达到 ``--run-tokens`` 后停止；
- usage 无法读取时按本轮上限记账。

安全面：
- 只调用 DeepSeek 的 OpenAI-compatible Chat Completions；
- 模型只允许读取 ``tasks/``、``packer/`` 和本次 run 目录；
- 不提供任意 shell、宿主文件编辑或网络工具；
- 唯一非读取动作是一次性写入 ``artifacts/<run>/app.wasm``，拒绝覆盖。

用法：run_factory.py <run_dir> [--model MODEL] [--run-tokens N]
                   [--max-iter N] [--max-output-tokens N]
"""

import argparse
import base64
import binascii
import hashlib
import json
import os
import re
import ssl
import sys
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from pathlib import Path
from typing import Callable
from urllib.parse import urlsplit

CRED = Path("/home/emb/project/.cloud-credentials.json")
LEDGER = Path("/home/emb/project/.cloud-usage/ledger.md")
FORGE = Path(__file__).resolve().parent.parent

HARNESS_VERSION = "deepseek-harness-v1"
MODEL_DEFAULT = "deepseek-flash"
BASE_URL_DEFAULT = "https://api.deepseek.com"
REMOTE_API_HOSTS = frozenset({"api.deepseek.com"})
LOCAL_API_HOSTS = frozenset({"127.0.0.1", "localhost"})
FACTORY_CAP_TOKENS = 18_000_000
WARN_RATIO = 0.8
RUN_TOKENS_DEFAULT = 2_000_000
MAX_ITER_DEFAULT = 60
MAX_OUTPUT_TOKENS_DEFAULT = 8_192
MAX_WASM_BYTES = 64 * 1024
MAX_INPUT_FILE_BYTES = 256 * 1024
MAX_HTTP_RESPONSE_BYTES = 4 * 1024 * 1024
MAX_CONTEXT_MESSAGES = 24
YUAN_PER_TOKEN = 4.0 / 1_000_000

_TERM = re.compile(r"^(\d+(?:\.\d+)?)([KkMm]?)$")
_RUN_NAME = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")


class BudgetError(Exception):
    pass


class HarnessError(Exception):
    pass


@dataclass(frozen=True)
class DeepSeekConfig:
    api_key: str
    base_url: str
    model: str


@dataclass(frozen=True)
class ChatReply:
    content: str
    total_tokens: int | None
    finish_reason: str


CompleteFn = Callable[
    [DeepSeekConfig, list[dict[str, str]], int, float], ChatReply
]


def parse_tokens(cell: str) -> int:
    """台账 tokens 格：1025161 / ~1.0M(估) / 63+76 / 1.5K。"""
    text = cell
    for mark in ("(估)", "（估）", "~", "≈", ",", " "):
        text = text.replace(mark, "")
    if not text:
        raise BudgetError(f"unparseable token cell: {cell!r}")
    total = 0
    for term in text.split("+"):
        match = _TERM.match(term)
        if not match:
            raise BudgetError(f"unparseable token cell: {cell!r}")
        scale = {"": 1, "K": 1_000, "M": 1_000_000}[match.group(2).upper()]
        total += int(round(float(match.group(1)) * scale))
    return total


def factory_tokens_used(text: str) -> int:
    used = 0
    for line in text.splitlines():
        if not line.startswith("|") or "工厂" not in line:
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if len(cells) < 4 or "工厂" not in cells[1]:
            raise BudgetError(f"malformed factory ledger row: {line!r}")
        used += parse_tokens(cells[3])
    return used


def budget_gate(
    used: int, run_tokens: int, cap: int = FACTORY_CAP_TOKENS
) -> str | None:
    """超限抛 BudgetError；返回预警文本或 None。"""
    if run_tokens <= 0:
        raise BudgetError("per-run token cap must be > 0")
    if used >= cap:
        raise BudgetError(f"factory budget exhausted: {used}/{cap}")
    if used + run_tokens > cap:
        raise BudgetError(
            f"projected {used}+{run_tokens} exceeds factory cap {cap}"
        )
    if used + run_tokens >= WARN_RATIO * cap:
        return f"factory budget >=80% after this run: {used + run_tokens}/{cap}"
    return None


def ledger_row(
    run: str, model: str, tokens: int | None, run_cap: int, note: str
) -> str:
    if not _RUN_NAME.fullmatch(run):
        raise BudgetError(f"unsafe run name for ledger: {run!r}")
    if tokens is None:
        cell = f"~{run_cap}(估)"
        cost = f"≈¥{run_cap * YUAN_PER_TOKEN:.3f}(估)"
        note += "；usage 未读出，按本轮上限记"
    else:
        cell = str(tokens)
        cost = f"¥{tokens * YUAN_PER_TOKEN:.3f}"
    clean_note = re.sub(r"[\r\n|]+", " ", note)
    return (
        f"| {time.strftime('%Y-%m-%d')} | 工厂 {run}"
        f"（{HARNESS_VERSION} 产 wasm） "
        f"| {model} | {cell} | {cost} | {clean_note} |\n"
    )


def load_deepseek_config(
    credential_path: Path = CRED,
    *,
    model_override: str | None = None,
    base_url_override: str | None = None,
) -> DeepSeekConfig:
    """只使用显式 DeepSeek 字段，不把通用/其他模型密钥送到 DeepSeek。"""
    file_config: dict[str, object] = {}
    if credential_path.is_file():
        try:
            parsed = json.loads(credential_path.read_text())
        except (json.JSONDecodeError, OSError) as exc:
            raise HarnessError("DeepSeek credential file is unreadable") from exc
        if not isinstance(parsed, dict):
            raise HarnessError("DeepSeek credential file must contain an object")
        file_config = parsed

    api_key = os.environ.get("DEEPSEEK_API_KEY") or file_config.get(
        "deepseek_api_key"
    )
    base_url = (
        base_url_override
        or os.environ.get("DEEPSEEK_BASE_URL")
        or file_config.get("deepseek_base_url")
        or BASE_URL_DEFAULT
    )
    model = (
        model_override
        or os.environ.get("DEEPSEEK_MODEL")
        or file_config.get("deepseek_model")
        or MODEL_DEFAULT
    )

    if not isinstance(api_key, str) or not api_key.strip():
        raise HarnessError(
            "missing DeepSeek credential: set DEEPSEEK_API_KEY or "
            "deepseek_api_key"
        )
    if not isinstance(base_url, str) or not base_url.strip():
        raise HarnessError("DeepSeek base URL is empty")
    if not isinstance(model, str) or not model.strip():
        raise HarnessError("DeepSeek model is empty")

    parsed_url = urlsplit(base_url)
    if parsed_url.username or parsed_url.password or parsed_url.query:
        raise HarnessError("DeepSeek base URL must not contain credentials/query")
    hostname = parsed_url.hostname
    if hostname not in REMOTE_API_HOSTS | LOCAL_API_HOSTS:
        raise HarnessError("DeepSeek base URL host is not allowlisted")
    if parsed_url.scheme != "https" and hostname not in LOCAL_API_HOSTS:
        raise HarnessError("DeepSeek base URL must use HTTPS")
    if not hostname:
        raise HarnessError("DeepSeek base URL has no host")

    return DeepSeekConfig(
        api_key=api_key.strip(),
        base_url=base_url.rstrip("/"),
        model=model.strip(),
    )


def _message_content(message: object) -> str:
    if not isinstance(message, dict):
        raise HarnessError("DeepSeek response has no message object")
    content = message.get("content")
    if isinstance(content, str):
        return content
    if isinstance(content, list):
        text_parts: list[str] = []
        for part in content:
            if not isinstance(part, dict):
                continue
            text = part.get("text")
            if isinstance(text, str):
                text_parts.append(text)
        if text_parts:
            return "".join(text_parts)
    raise HarnessError("DeepSeek response content is not text")


def deepseek_complete(
    config: DeepSeekConfig,
    messages: list[dict[str, str]],
    max_output_tokens: int,
    timeout: float,
) -> ChatReply:
    parsed_url = urlsplit(config.base_url)
    if parsed_url.hostname not in REMOTE_API_HOSTS | LOCAL_API_HOSTS:
        raise HarnessError("DeepSeek request target is not allowlisted")
    if parsed_url.scheme != "https" and parsed_url.hostname not in LOCAL_API_HOSTS:
        raise HarnessError("DeepSeek request target must use HTTPS")
    body = json.dumps(
        {
            "model": config.model,
            "messages": messages,
            "max_tokens": max_output_tokens,
            "stream": False,
        }
    ).encode()
    request = urllib.request.Request(
        config.base_url + "/chat/completions",
        data=body,
        headers={
            "Authorization": "Bearer " + config.api_key,
            "Content-Type": "application/json",
            "Accept": "application/json",
        },
        method="POST",
    )
    try:
        with urllib.request.urlopen(
            request, timeout=timeout, context=ssl.create_default_context()
        ) as response:
            raw = response.read(MAX_HTTP_RESPONSE_BYTES + 1)
    except urllib.error.HTTPError as exc:
        exc.close()
        raise HarnessError(f"DeepSeek HTTP error: {exc.code}") from exc
    except urllib.error.URLError as exc:
        raise HarnessError("DeepSeek transport error") from exc
    except (OSError, TimeoutError) as exc:
        raise HarnessError("DeepSeek transport I/O error") from exc

    if len(raw) > MAX_HTTP_RESPONSE_BYTES:
        raise HarnessError("DeepSeek response exceeds size limit")
    try:
        payload = json.loads(raw)
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise HarnessError("DeepSeek response is not valid JSON") from exc
    if not isinstance(payload, dict):
        raise HarnessError("DeepSeek response must be an object")
    choices = payload.get("choices")
    if not isinstance(choices, list) or not choices:
        raise HarnessError("DeepSeek response has no choices")
    choice = choices[0]
    if not isinstance(choice, dict):
        raise HarnessError("DeepSeek choice is malformed")
    content = _message_content(choice.get("message"))
    finish_reason = choice.get("finish_reason")
    if not isinstance(finish_reason, str):
        finish_reason = "unknown"
    if finish_reason == "length":
        raise HarnessError("DeepSeek output truncated by max token limit")

    total_tokens: int | None = None
    usage = payload.get("usage")
    if isinstance(usage, dict):
        total = usage.get("total_tokens")
        if isinstance(total, int) and total > 0:
            total_tokens = total
        else:
            prompt = usage.get("prompt_tokens")
            completion = usage.get("completion_tokens")
            if (
                isinstance(prompt, int)
                and isinstance(completion, int)
                and prompt + completion > 0
            ):
                total_tokens = prompt + completion
    return ChatReply(content, total_tokens, finish_reason)


def parse_action(content: str) -> dict[str, object]:
    try:
        action = json.loads(content)
    except json.JSONDecodeError as exc:
        raise HarnessError("model response must be exactly one JSON object") from exc
    if not isinstance(action, dict):
        raise HarnessError("model action must be a JSON object")
    kind = action.get("action")
    if kind == "read_file":
        allowed = {"action", "path"}
    elif kind == "deliver_wasm":
        allowed = {"action", "wasm_b64", "note"}
    elif kind == "abort":
        allowed = {"action", "reason"}
    else:
        raise HarnessError(f"unsupported model action: {kind!r}")
    unknown = set(action) - allowed
    if unknown:
        raise HarnessError(f"model action has unknown fields: {sorted(unknown)!r}")
    if kind == "read_file" and not isinstance(action.get("path"), str):
        raise HarnessError("read_file.path must be a string")
    if kind == "deliver_wasm":
        if not isinstance(action.get("wasm_b64"), str):
            raise HarnessError("deliver_wasm.wasm_b64 must be a string")
        note = action.get("note", "")
        if not isinstance(note, str):
            raise HarnessError("deliver_wasm.note must be a string")
    if kind == "abort" and not isinstance(action.get("reason"), str):
        raise HarnessError("abort.reason must be a string")
    return action


def validate_wasm(data: bytes) -> None:
    if len(data) > MAX_WASM_BYTES:
        raise HarnessError(f"app.wasm exceeds {MAX_WASM_BYTES} bytes")
    if len(data) < 8 or data[:8] != b"\x00asm\x01\x00\x00\x00":
        raise HarnessError("app.wasm has invalid magic/version")


def read_harness_file(path_text: object, run_dir: Path) -> str:
    if not isinstance(path_text, str) or not path_text:
        raise HarnessError("read_file.path must be a non-empty string")
    relative = Path(path_text)
    if relative.is_absolute():
        raise HarnessError("read_file.path must be relative to factory/forge")
    candidate = (FORGE / relative).resolve()
    allowed_roots = (
        (FORGE / "tasks").resolve(),
        (FORGE / "packer").resolve(),
        run_dir.resolve(),
    )
    if not any(
        candidate == root or root in candidate.parents for root in allowed_roots
    ):
        raise HarnessError(f"read_file path is outside allowed roots: {path_text}")
    if not candidate.is_file():
        raise HarnessError(f"read_file target is not a regular file: {path_text}")
    if candidate.stat().st_size > MAX_INPUT_FILE_BYTES:
        raise HarnessError(f"read_file target exceeds {MAX_INPUT_FILE_BYTES} bytes")
    try:
        return candidate.read_text()
    except (OSError, UnicodeDecodeError) as exc:
        raise HarnessError(f"read_file cannot read text file: {path_text}") from exc


def deliver_wasm(encoded: object, run_dir: Path) -> tuple[int, str]:
    if not isinstance(encoded, str) or not encoded:
        raise HarnessError("deliver_wasm.wasm_b64 must be a non-empty string")
    try:
        data = base64.b64decode(encoded, validate=True)
    except (binascii.Error, ValueError) as exc:
        raise HarnessError("deliver_wasm.wasm_b64 is not valid base64") from exc
    validate_wasm(data)

    run_dir.mkdir(parents=True, mode=0o700, exist_ok=True)
    output = run_dir / "app.wasm"
    try:
        with output.open("xb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
    except FileExistsError as exc:
        raise HarnessError("app.wasm already exists; existing evidence is immutable") from exc
    except OSError as exc:
        raise HarnessError("app.wasm delivery failed; do not retry implicitly") from exc
    return len(data), f"sha256={hashlib.sha256(data).hexdigest()}"


def system_prompt() -> str:
    return (
        "You are the Entelea Forge DeepSeek coding harness. "
        "Return exactly one JSON object and no Markdown. "
        'Allowed actions: {"action":"read_file","path":"relative/path"}, '
        '{"action":"deliver_wasm","wasm_b64":"base64","note":"optional"}, '
        '{"action":"abort","reason":"why"}. '
        "Only tasks/, packer/, and this run directory are readable. "
        "There is no shell or arbitrary write tool. "
        "Deliver only a valid WebAssembly v1 binary of at most 65536 bytes. "
        "Never request or expose credentials, private keys, or host paths."
    )


def _trim_context(messages: list[dict[str, str]]) -> None:
    while len(messages) > MAX_CONTEXT_MESSAGES:
        del messages[2:4]


def run_deepseek_harness(
    config: DeepSeekConfig,
    task: str,
    run_dir: Path,
    *,
    run_tokens: int,
    max_iter: int,
    max_output_tokens: int,
    timeout: float,
    complete: CompleteFn = deepseek_complete,
) -> tuple[int | None, str]:
    messages = [
        {"role": "system", "content": system_prompt()},
        {"role": "user", "content": task},
    ]
    total_tokens = 0
    usage_missing = False
    for _ in range(max_iter):
        reply = complete(config, messages, max_output_tokens, timeout)
        if reply.total_tokens is None:
            usage_missing = True
        else:
            total_tokens += reply.total_tokens
            if total_tokens > run_tokens:
                raise HarnessError(
                    f"DeepSeek token budget exceeded: {total_tokens}>{run_tokens}"
                )
        messages.append({"role": "assistant", "content": reply.content})
        action = parse_action(reply.content)
        kind = action["action"]
        if kind == "read_file":
            if usage_missing:
                raise HarnessError(
                    "DeepSeek usage is unavailable; refusing a follow-up request"
                )
            content = read_harness_file(action.get("path"), run_dir)
            messages.append(
                {
                    "role": "user",
                    "content": json.dumps(
                        {
                            "tool_result": "read_file",
                            "path": action["path"],
                            "content": content,
                        },
                        ensure_ascii=False,
                    ),
                }
            )
            _trim_context(messages)
            continue
        if kind == "deliver_wasm":
            size, digest = deliver_wasm(action.get("wasm_b64"), run_dir)
            note = action.get("note", "")
            if not note:
                note = "DeepSeek delivered app.wasm"
            return (
                None if usage_missing else total_tokens,
                f"{note} / {size}B / {digest}",
            )
        reason = action.get("reason")
        if not isinstance(reason, str) or not reason:
            raise HarnessError("abort.reason must be a non-empty string")
        raise HarnessError(f"DeepSeek harness aborted: {reason}")
    raise HarnessError(
        f"DeepSeek harness exhausted {max_iter} iterations without delivery"
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_dir", type=Path)
    parser.add_argument("--model")
    parser.add_argument("--base-url")
    parser.add_argument("--run-tokens", type=int, default=RUN_TOKENS_DEFAULT)
    parser.add_argument("--max-iter", type=int, default=MAX_ITER_DEFAULT)
    parser.add_argument(
        "--max-output-tokens", type=int, default=MAX_OUTPUT_TOKENS_DEFAULT
    )
    parser.add_argument("--timeout", type=float, default=90.0)
    args = parser.parse_args(argv)

    try:
        if not LEDGER.is_file():
            raise BudgetError(f"ledger missing: {LEDGER}")
        used = factory_tokens_used(LEDGER.read_text())
        warn = budget_gate(used, args.run_tokens)
    except BudgetError as exc:
        print(f"FAIL: budget gate: {exc}", file=sys.stderr)
        return 2
    if warn:
        print(f"warn: {warn}", file=sys.stderr)

    if args.max_iter <= 0:
        print("FAIL: --max-iter must be > 0", file=sys.stderr)
        return 2
    if args.max_output_tokens <= 0:
        print("FAIL: --max-output-tokens must be > 0", file=sys.stderr)
        return 2
    if args.timeout <= 0:
        print("FAIL: --timeout must be > 0", file=sys.stderr)
        return 2

    run_dir = args.run_dir.resolve()
    artifacts = (FORGE / "artifacts").resolve()
    if run_dir.parent != artifacts or not _RUN_NAME.fullmatch(run_dir.name):
        print(f"FAIL: run_dir must be {FORGE}/artifacts/<safe-run-name>", file=sys.stderr)
        return 2
    wasm = run_dir / "app.wasm"
    if wasm.exists():
        print(
            f"FAIL: {wasm} exists (prior evidence is not overwritten)",
            file=sys.stderr,
        )
        return 2

    try:
        brief = (FORGE / "tasks/factory-brief.md").read_text()
    except OSError as exc:
        print(f"FAIL: factory brief is unreadable: {exc}", file=sys.stderr)
        return 2
    task = (
        brief
        + "\n\nUse the deliver_wasm action once; do not include a host path.\n"
    )
    started = time.time()
    tokens: int | None = None
    model_used = args.model or MODEL_DEFAULT
    note = "未交付"
    rc = 1
    try:
        config = load_deepseek_config(
            model_override=args.model, base_url_override=args.base_url
        )
        model_used = config.model
        tokens, note = run_deepseek_harness(
            config,
            task,
            run_dir,
            run_tokens=args.run_tokens,
            max_iter=args.max_iter,
            max_output_tokens=args.max_output_tokens,
            timeout=args.timeout,
            complete=deepseek_complete,
        )
        if not wasm.is_file():
            raise HarnessError("DeepSeek harness did not deliver app.wasm")
        rc = 0
    except (HarnessError, OSError) as exc:
        note = f"{note} / {exc}"
        print(f"FAIL: {note}", file=sys.stderr)

    final_note = f"{note} / {time.time() - started:.0f}s"
    try:
        with LEDGER.open("a") as stream:
            stream.write(
                ledger_row(
                    run_dir.name,
                    model_used,
                    tokens,
                    args.run_tokens,
                    final_note,
                )
            )
    except (OSError, BudgetError) as exc:
        print(
            f"FAIL: operation ended but ledger write failed: {exc}",
            file=sys.stderr,
        )
        return 3

    print(f"{'OK' if rc == 0 else 'FAIL'}: {note}，tokens≈{tokens}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
