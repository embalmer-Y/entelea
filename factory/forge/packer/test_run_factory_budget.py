#!/usr/bin/env python3
"""run_factory 预算闸离线单测（RF1 #10；不调用 DeepSeek、不联网）。"""

import base64
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_factory as rf  # noqa: E402

HDR = (
    "| 日期 | 用途 | 模型 | tokens（约） | 估算成本 | 结果 |\n"
    "| --- | --- | --- | --- | --- | --- |\n"
)


def row(purpose: str, tokens: str) -> str:
    return f"| 2026-11-09 | {purpose} | m | {tokens} | ¥0 | r |\n"


class ParseTokens(unittest.TestCase):
    def test_forms(self):
        self.assertEqual(rf.parse_tokens("1025161"), 1025161)
        self.assertEqual(rf.parse_tokens("~1.0M(估)"), 1_000_000)
        self.assertEqual(rf.parse_tokens("~0.5M(估)"), 500_000)
        self.assertEqual(rf.parse_tokens("63+76"), 139)
        self.assertEqual(rf.parse_tokens("1.5K"), 1500)
        self.assertEqual(rf.parse_tokens("≈2,000"), 2000)

    def test_unparseable_fails_closed(self):
        for bad in ("", "未读出", "1.0G", "-5", "12abc", "~", "1++2"):
            with self.assertRaises(rf.BudgetError, msg=bad):
                rf.parse_tokens(bad)


class LedgerSum(unittest.TestCase):
    def test_only_factory_rows(self):
        text = (
            HDR
            + row("工厂 run001", "~1.0M(估)")
            + row("冒烟", "999999")
            + row("工厂 run002", "1025161")
        )
        self.assertEqual(rf.factory_tokens_used(text), 2_025_161)

    def test_bad_factory_row_fails_closed(self):
        with self.assertRaises(rf.BudgetError):
            rf.factory_tokens_used(HDR + row("工厂 run009", "unknown"))
        with self.assertRaises(rf.BudgetError):
            rf.factory_tokens_used(HDR + "| 2026 | 工厂 run009 |\n")

    def test_real_ledger_parses(self):
        if not rf.LEDGER.is_file():
            self.skipTest("ledger absent")
        self.assertGreater(rf.factory_tokens_used(rf.LEDGER.read_text()), 0)

    def test_unread_usage_row_roundtrips_as_cap(self):
        r = rf.ledger_row("run9", "m", None, 2_000_000, "x")
        self.assertEqual(rf.factory_tokens_used(HDR + r), 2_000_000)
        r = rf.ledger_row("run9", "m", 1234, 2_000_000, "x")
        self.assertEqual(rf.factory_tokens_used(HDR + r), 1234)


class Gate(unittest.TestCase):
    CAP = rf.FACTORY_CAP_TOKENS

    def test_under_cap(self):
        self.assertIsNone(rf.budget_gate(0, 2_000_000))

    def test_warn_at_80_percent_projected(self):
        self.assertIsNotNone(rf.budget_gate(int(self.CAP * 0.8) - 1, 1))

    def test_exhausted_or_projected_over_rejects(self):
        for used, run in (
            (self.CAP, 1),
            (self.CAP + 5, 1),
            (self.CAP - 1_000_000, 2_000_000),
        ):
            with self.assertRaises(rf.BudgetError):
                rf.budget_gate(used, run)
        self.assertIsNotNone(rf.budget_gate(self.CAP - 2_000_000, 2_000_000))

    def test_nonpositive_run_cap_rejects(self):
        with self.assertRaises(rf.BudgetError):
            rf.budget_gate(0, 0)


class DeepSeekConfigTest(unittest.TestCase):
    def test_requires_explicit_deepseek_credential(self):
        with tempfile.TemporaryDirectory() as directory:
            credentials = Path(directory) / "credentials.json"
            credentials.write_text(json.dumps({"llm_api_key": "wrong-provider"}))
            with mock.patch.dict(os.environ, {}, clear=True):
                with self.assertRaises(rf.HarnessError):
                    rf.load_deepseek_config(credentials)

    def test_deepseek_fields_and_https(self):
        with tempfile.TemporaryDirectory() as directory:
            credentials = Path(directory) / "credentials.json"
            credentials.write_text(
                json.dumps(
                    {
                        "deepseek_api_key": "test-key",
                        "deepseek_model": "test-model",
                    }
                )
            )
            with mock.patch.dict(os.environ, {}, clear=True):
                config = rf.load_deepseek_config(credentials)
            self.assertEqual(config.model, "test-model")
            self.assertEqual(config.base_url, rf.BASE_URL_DEFAULT)
            self.assertEqual(config.api_key, "test-key")

    def test_rejects_non_deepseek_host_to_prevent_key_exfiltration(self):
        with mock.patch.dict(
            os.environ,
            {
                "DEEPSEEK_API_KEY": "test-key",
                "DEEPSEEK_BASE_URL": "https://attacker.example",
            },
            clear=True,
        ):
            with self.assertRaises(rf.HarnessError):
                rf.load_deepseek_config(Path("/nonexistent"))

    def test_allows_localhost_only_for_offline_tests(self):
        with mock.patch.dict(
            os.environ,
            {
                "DEEPSEEK_API_KEY": "test-key",
                "DEEPSEEK_BASE_URL": "http://127.0.0.1:9",
            },
            clear=True,
        ):
            config = rf.load_deepseek_config(Path("/nonexistent"))
        self.assertEqual(config.base_url, "http://127.0.0.1:9")


class HarnessBoundaryTest(unittest.TestCase):
    def test_action_shape_is_strict(self):
        self.assertEqual(
            rf.parse_action('{"action":"abort","reason":"stop"}'),
            {"action": "abort", "reason": "stop"},
        )
        for malformed in (
            "",
            "```json\n{}\n```",
            '{"action":"unknown"}',
            '{"action":"read_file","path":"tasks/factory-brief.md","extra":1}',
        ):
            with self.subTest(malformed=malformed):
                with self.assertRaises(rf.HarnessError):
                    rf.parse_action(malformed)

    def test_read_path_stays_in_allowed_roots(self):
        with tempfile.TemporaryDirectory() as directory:
            run_dir = Path(directory)
            with self.assertRaises(rf.HarnessError):
                rf.read_harness_file("../../README.md", run_dir)
            with self.assertRaises(rf.HarnessError):
                rf.read_harness_file("/etc/passwd", run_dir)

    def test_wasm_delivery_is_create_only(self):
        wasm = b"\0asm\x01\0\0\0"
        with tempfile.TemporaryDirectory() as directory:
            run_dir = Path(directory) / "run"
            size, digest = rf.deliver_wasm(base64.b64encode(wasm).decode(), run_dir)
            self.assertEqual(size, len(wasm))
            self.assertIn("sha256=", digest)
            with self.assertRaises(rf.HarnessError):
                rf.deliver_wasm(base64.b64encode(wasm).decode(), run_dir)

    def test_harness_read_then_deliver_without_network(self):
        wasm = b"\0asm\x01\0\0\0"
        replies = iter(
            (
                rf.ChatReply(
                    '{"action":"read_file","path":"tasks/factory-brief.md"}',
                    123,
                    "stop",
                ),
                rf.ChatReply(
                    json.dumps(
                        {
                            "action": "deliver_wasm",
                            "wasm_b64": base64.b64encode(wasm).decode(),
                            "note": "offline proof",
                        }
                    ),
                    234,
                    "stop",
                ),
            )
        )

        def complete(config, _messages, max_output_tokens, _timeout):
            self.assertEqual(config.model, "deepseek-flash")
            self.assertLessEqual(max_output_tokens, rf.MAX_OUTPUT_TOKENS_DEFAULT)
            return next(replies)

        with tempfile.TemporaryDirectory() as directory:
            run_dir = Path(directory) / "run"
            tokens, note = rf.run_deepseek_harness(
                rf.DeepSeekConfig("key", "https://example.test", "deepseek-flash"),
                "task",
                run_dir,
                run_tokens=1000,
                max_iter=2,
                max_output_tokens=rf.MAX_OUTPUT_TOKENS_DEFAULT,
                timeout=1.0,
                complete=complete,
            )
            self.assertEqual(tokens, 357)
            self.assertIn("offline proof", note)
            self.assertEqual((run_dir / "app.wasm").read_bytes(), wasm)

    def test_missing_usage_blocks_follow_up_network_turn(self):
        calls = 0

        def complete(config, messages, max_output_tokens, timeout):
            nonlocal calls
            calls += 1
            return rf.ChatReply(
                '{"action":"read_file","path":"tasks/factory-brief.md"}',
                None,
                "stop",
            )

        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(rf.HarnessError):
                rf.run_deepseek_harness(
                    rf.DeepSeekConfig(
                        "key", "https://api.deepseek.com", "deepseek-flash"
                    ),
                    "task",
                    Path(directory) / "run",
                    run_tokens=1000,
                    max_iter=2,
                    max_output_tokens=1,
                    timeout=1.0,
                    complete=complete,
                )
        self.assertEqual(calls, 1)


class MainRefusesBeforeHarness(unittest.TestCase):
    def run_main(self, ledger_text, argv):
        with tempfile.TemporaryDirectory() as d:
            led = Path(d) / "ledger.md"
            if ledger_text is not None:
                led.write_text(ledger_text)
            saved = rf.LEDGER
            rf.LEDGER = led
            calls = []

            def complete(*args, **_kwargs):
                calls.append(args)
                raise AssertionError("DeepSeek request must not run")

            saved_complete = rf.deepseek_complete
            rf.deepseek_complete = complete
            try:
                with redirect_stderr(io.StringIO()):
                    rc = rf.main(argv)
            finally:
                rf.LEDGER = saved
                rf.deepseek_complete = saved_complete
            return rc, bool(calls)

    def test_exhausted_budget_no_deepseek_request(self):
        text = HDR + row("工厂 big", f"{rf.FACTORY_CAP_TOKENS}")
        rc, imported = self.run_main(text, [str(rf.FORGE / "artifacts/runX")])
        self.assertEqual(rc, 2)
        self.assertFalse(imported)

    def test_missing_or_bad_ledger_fails_closed(self):
        self.assertEqual(self.run_main(None, ["x"])[0], 2)
        self.assertEqual(self.run_main(HDR + row("工厂 a", "?"), ["x"])[0], 2)

    def test_bad_args_refused(self):
        argv_bad = (
            ["/tmp/elsewhere"],
            [str(rf.FORGE / "artifacts/runX"), "--max-iter", "0"],
            [str(rf.FORGE / "artifacts/runX"), "--run-tokens", "0"],
        )
        for argv in argv_bad:
            rc, imported = self.run_main(HDR, argv)
            self.assertEqual(rc, 2, argv)
            self.assertFalse(imported)

    def test_existing_evidence_not_overwritten(self):
        run004 = rf.FORGE / "artifacts/run004"
        self.assertTrue((run004 / "app.wasm").exists(), "run004 evidence missing")
        rc, imported = self.run_main(HDR, [str(run004)])
        self.assertEqual(rc, 2)
        self.assertFalse(imported)


class ModuleImportIsRuntimeFree(unittest.TestCase):
    def test_import_does_not_load_old_sdk(self):
        code = (
            "import sys; sys.path.insert(0, %r); import run_factory; "
            "print('openhands' in ' '.join(sys.modules))"
            % str(Path(__file__).resolve().parent)
        )
        out = subprocess.run(
            [sys.executable, "-c", code], check=True, capture_output=True, text=True
        ).stdout.strip()
        self.assertEqual(out, "False")


if __name__ == "__main__":
    unittest.main()
