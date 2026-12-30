# SPDX-License-Identifier: Apache-2.0
"""独立构造端口输入，核对 C 端解释和返回的固定宽度结果。"""

import platform
import struct
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/windows-x86_64/ucrt64"
PROGRAM = BUILD / "test-projection.exe"


def field(number: int, data: bytes) -> bytes:
    return bytes((number, len(data))) + data


def check(path: Path, packet: bytes, expected: tuple[int, int] | None) -> None:
    path.write_bytes(packet)
    run = subprocess.run([PROGRAM, path], capture_output=True, check=False)
    # 退出码 1 专指拒绝输入。崩溃、文件错误和编码失败绝不当作通过。
    if expected is None:
        if run.returncode != 1 or run.stdout:
            raise AssertionError((packet.hex(), run))
        return
    if run.returncode:
        raise AssertionError((packet.hex(), run))
    code, number, raw = run.stdout.decode("ascii").split()
    actual = int(code), int(number)
    if actual != expected or struct.unpack(">iQ", bytes.fromhex(raw)) != expected:
        raise AssertionError((expected, actual, raw))


def exercise(path: Path) -> None:
    text = field(3, "时".encode())
    note = field(128, b"ignored")
    # 包含零、高位、非对称值和最大值。独立于 C 枚举的底层宽度。
    numbers = (0, 1, 0x0102030405060708, 1 << 63, (1 << 64) - 1)
    for code in range(-16, 2):
        for number in numbers:
            seq = field(2, struct.pack(">Q", number))
            result = field(1, struct.pack(">i", code))
            packet = b"\x01" + note + seq + text + result
            check(path, packet, (code, number))

    result = field(1, b"\xff\xff\xff\xf7")
    seq = field(2, struct.pack(">Q", 41))
    prefix = b"\x01" + result + seq
    valid = prefix + text
    for char in ("\0", "\x7f", "\x80", "é", "\u0800", "\ud7ff",
                 "\ue000", "\uffff", "\U00010000", "\U0010ffff"):
        check(path, prefix + field(3, char.encode()), (-9, 41))
    # 64 字节恰好装满。已声明的附注可以跳过，不能截短后再接受。
    full = valid + field(128, bytes(62 - len(valid)))
    check(path, full, (-9, 41))
    bad = [valid[:end] for end in range(len(valid))]
    bad += [b"\x02" + valid[1:], valid + result, valid + seq, valid + text,
            valid + note + note, valid + field(4, b""), valid + b"\x80",
            valid + b"\x80\xff", valid + field(128, bytes(63 - len(valid))),
            b"\x01" + result + text, b"\x01" + text + seq]
    # 低位为可用值的超宽字段和小端的 -9 都不能被默许为合法结果。
    for raw in (struct.pack("<i", -9), struct.pack(">q", -9), b"\0" * 3,
                struct.pack(">i", -17), struct.pack(">i", 2)):
        bad.append(b"\x01" + field(1, raw) + seq + text)
    for raw in (b"", b"\x80", b"\xc0\x80", b"\xe0\x80\x80", b"\xe4\xb8",
                b"\xed\xa0\x80", b"\xf0\x80\x80\x80", b"\xf4\x90\x80\x80",
                b"\xf5\x80\x80\x80", b"\xc2A", b"ab"):
        bad.append(prefix + field(3, raw))
    for packet in bad:
        check(path, packet, None)
    print(f"PASS: C/Python projection, 90 numeric pairs, 11 boundaries, "
          f"{len(bad)} rejected packets")


if __name__ == "__main__":
    runtime = platform.python_implementation(), platform.python_version()
    print(*runtime)
    if runtime != ("CPython", "3.12.10"):
        raise SystemExit("Expected CPython 3.12.10 for projection tests")
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        exercise(Path(directory) / "packet.bin")
