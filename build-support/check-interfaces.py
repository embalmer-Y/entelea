# SPDX-License-Identifier: Apache-2.0
"""核对项目 C 接口的拼写和公开注释。类型、链接和行为仍由编译器和测试验证。"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# 项目函数从首列开始，返回类型可独占一行。参数可含函数指针，但不能
# 跨过分号或函数体。先遮掉字面量和注释，保留偏移以便给出源文件行号。
IGNORED = re.compile(r"""/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'""",
                     re.DOTALL)
FUNCTION = re.compile(
    r"^(\w[\w *]*[ *\n])(\w+)\s*\((?!\*)([^;{}]*)\)\s*([;{])", re.MULTILINE
)
CALLBACK = re.compile(r"\(\s*(?:__stdcall\s+)?\*(\w+)\s*\)\s*\(([^()]*)\)")
STRUCT = re.compile(r"^struct (\w+) \{([^{}]*)\};", re.MULTILINE)
TAG = re.compile(r"^ \* @(\w+):[ \t]*\S", re.MULTILINE)


def masked(text):
    return IGNORED.sub(lambda m: re.sub(r"[^\n]", " ", m[0]), text)


def identifiers(declaration):
    """取得参数或同一行声明的字段。回调内部的逗号不分隔外层参数。"""
    declaration = CALLBACK.sub(r" \1", declaration)
    if declaration.strip() == "void":
        return []
    names = []
    for item in declaration.split(","):
        match = re.search(r"(\w+)\s*(?:\[[^]]*\]\s*)*$", item)
        if not match:
            raise ValueError(f"无法识别声明 {item.strip()!r}")
        names.append(match[1])
    return names


def documentation(source, position, title, names, function):
    """只接受紧贴本声明的 kernel-doc，避免从上一个接口误取参数说明。"""
    start = source.rfind("/*", 0, position)
    comment = source[start:position].rstrip()
    if not comment.startswith("/**\n") or not comment.endswith("*/"):
        raise ValueError(f"{title} 缺少 kernel-doc")
    if not comment.startswith(f"/**\n * {title} - "):
        raise ValueError(f"注释标题应为 {title}")
    tags = TAG.findall(comment)
    if tags != names:
        raise ValueError(f"{title} 注释 {tags} 与声明 {names} 不一致")
    if function and not re.search(r"^ \* Return:[ \t]*\S", comment, re.MULTILINE):
        raise ValueError(f"{title} 缺少返回值说明")


def main():
    errors = []
    declarations = {}
    definitions = {}
    public_count = struct_count = function_count = 0
    paths = sorted(path for folder in ("framework", "tests")
                   for path in (ROOT / folder).rglob("*")
                   if path.suffix in (".c", ".h"))
    for path in paths:
        relative = path.relative_to(ROOT)
        source = path.read_text(encoding="utf-8")
        code = masked(source)
        public = "include" in relative.parts and path.suffix == ".h"
        if public:
            for line in source.splitlines():
                if re.match(r"\s*#\s*include\b", line) and (
                    '"' in line or "/src/" in line or "../" in line
                ):
                    errors.append(f"{relative} 公开头引用非公开路径 {line}")

        if path.suffix == ".h":
            for callback in CALLBACK.finditer(code):
                try:
                    if any(len(arg) == 1 for arg in identifiers(callback[2])):
                        raise ValueError("回调存在单字母形参")
                except ValueError as error:
                    errors.append(f"{relative} {callback[1]} {error}")

        # 项目函数体的左大括号独占首列。若新增写法超出上述语法，
        # 要求扩展检查器，避免漏掉一个定义却报告全部通过。
        matches = list(FUNCTION.finditer(code))
        bodies = {m.end() - 1 for m in matches if m[4] == "{"}
        for brace in re.finditer(r"^\{", code, re.MULTILINE):
            if brace.start() not in bodies:
                errors.append(f"{relative} 未识别的函数体，偏移 {brace.start()}")

        for match in matches:
            prefix, name, parameters, end = match.groups()
            line_number = source.count("\n", 0, match.start()) + 1
            location = f"{relative}:{line_number}"
            try:
                names = identifiers(parameters)
                if any(len(param) == 1 for param in names):
                    raise ValueError(f"{name} 存在单字母形参 {names}")
                if public:
                    documentation(source, match.start(), name + "()", names, True)
                    public_count += 1
            except ValueError as error:
                errors.append(f"{location} {error}")
                continue
            if end == "{":
                function_count += 1
            # 静态函数只在本翻译单元可见，其他模块可以使用同名辅助函数。
            if "static" in prefix.split() or name == "main":
                continue
            table = declarations if end == ";" else definitions
            if name in table:
                errors.append(f"{location} {name} 与 {table[name][1]} 重复")
            table[name] = names, location

        if public:
            for match in STRUCT.finditer(code):
                try:
                    names = []
                    for field in match[2].split(";"):
                        if field.strip():
                            names.extend(identifiers(field))
                    documentation(source, match.start(), "struct " + match[1],
                                  names, False)
                    struct_count += 1
                except ValueError as error:
                    errors.append(f"{relative} {error}")

    for name, (names, location) in declarations.items():
        if name not in definitions:
            errors.append(f"{location} 找不到 {name} 的定义")
            continue
        actual, where = definitions[name]
        if names != actual:
            errors.append(f"{location} {name}{names} 与 {where} {actual} 不一致")
    for name, (_, location) in definitions.items():
        if name not in declarations:
            errors.append(f"{location} 找不到 {name} 的声明")
    if not paths or not public_count:
        errors.append("未找到项目源码或公开 API，请检查扫描路径")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"PASS: {len(paths)} files, {function_count} function bodies, "
          f"{len(declarations)} declaration pairs, {public_count} public APIs, "
          f"{struct_count} public structs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
