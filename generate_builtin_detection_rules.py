"""Generate fixed, single-event Sigma rule tables for the kernel detection rule evaluator.

The Agent validator is the eligibility gate. This script preserves the
validated rule's field comparisons and Boolean condition without running
the Agent or parsing YAML in the driver.

Usage:
    python generate_builtin_detection_rules.py --agent .build/windows-msvc-x64/Agent/Debug/ArgusAgent.exe
"""

from __future__ import annotations

import argparse
import re
import subprocess
from dataclasses import dataclass
from pathlib import Path

import yaml


ROOT = Path(__file__).resolve().parent
DEFAULT_SOURCE = ROOT.parent / "sigma_windows_policy.yml"
DEFAULT_OUTPUT = ROOT / "Kernel/Private/Protection/Rule.cpp"
DEFAULT_AGENT = ROOT / ".build/windows-msvc-x64/Agent/Debug/ArgusAgent.exe"
BEGIN = "    // BEGIN SIGMAHQ BUILTIN RULES"
END = "    // END SIGMAHQ BUILTIN RULES"
TABLE = re.compile(r"    static constexpr FRule BuiltInRules\[\] = \{\n.*?\n    \};", re.S)
CPP_ENTRY = re.compile(
    r'\{\s*"([^"]+)",\s*(?:Argus::Policy::)?(EEventFieldType|EEventType)::(\w+)\s*\}'
)


def enum_map(source: str, begin: str, end: str, enum_name: str) -> dict[str, str]:
    section = source.split(begin, 1)[1].split(end, 1)[0]
    return {
        spelling: member
        for spelling, kind, member in CPP_ENTRY.findall(section)
        if kind == enum_name
    }


def validator_accepted(agent: Path, source: Path, document_count: int) -> set[int]:
    result = subprocess.run(
        [str(agent), "--validate-sigma", str(source)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=True,
    )
    lines = (result.stdout + result.stderr).splitlines()
    summary = next(
        (re.fullmatch(r"documents=(\d+) encodable=(\d+) rejected=(\d+)", line) for line in lines
         if line.startswith("documents=")),
        None,
    )
    if summary is None or int(summary[1]) != document_count:
        raise ValueError("Agent validator did not inspect the expected document count")
    rejected = set()
    for line in lines:
        match = re.match(r"document (\d+): ", line)
        if match:
            rejected.add(int(match[1]))
    if len(rejected) != int(summary[3]) or document_count - len(rejected) != int(summary[2]):
        raise ValueError("Agent validator summary and rejection list disagree")
    return set(range(1, document_count + 1)) - rejected


def cpp_wide(value: str) -> str:
    parts = ['L"']
    for char in value:
        codepoint = ord(char)
        if char == "\\": parts.append("\\\\")
        elif char == '"': parts.append('\\"')
        elif char == "?": parts.append("\\?")
        elif char == "\n": parts.append("\\n")
        elif char == "\r": parts.append("\\r")
        elif char == "\t": parts.append("\\t")
        elif codepoint == 0 or codepoint < 32 or 0xD800 <= codepoint <= 0xDFFF:
            raise ValueError("comparison value contains an unsupported code point")
        elif codepoint < 127: parts.append(char)
        elif codepoint <= 0xFFFF: parts.append(f"\\u{codepoint:04X}")
        else: parts.append(f"\\U{codepoint:08X}")
    parts.append('"')
    return "".join(parts)


@dataclass
class CompiledRule:
    document: int
    rule_id: str
    title: str
    event: str
    predicates: list[tuple[str, str, str]]
    instructions: list[str]
    max_depth: int


def convert_rule(
    document: int,
    rule: dict,
    fields: dict[str, str],
    events: dict[str, str],
) -> CompiledRule:
    logsource = rule["logsource"]
    if logsource["product"].lower() != "windows":
        raise ValueError("non-Windows log source passed validation")
    if "service" in logsource:
        raise ValueError("kernel callback rules do not support logsource.service")
    event = events[logsource["category"].lower()]
    detection = rule["detection"]
    predicates: list[tuple[str, str, str]] = []
    instructions: list[str] = []

    def append_field(raw_field: str, raw_values: object) -> None:
        parts = raw_field.split("|")
        field = fields[parts[0]]
        match = "Equals"
        case = "IgnoreCase"
        all_values = False
        for modifier in parts[1:]:
            modifier = modifier.lower()
            if modifier in ("contains", "startswith", "endswith"):
                match = {"contains": "Contains", "startswith": "StartsWith", "endswith": "EndsWith"}[modifier]
            elif modifier == "all":
                all_values = True
            elif modifier == "cased":
                case = "MatchCase"
            else:
                raise ValueError(f"unsupported modifier after Agent validation: {modifier}")
        values = raw_values if isinstance(raw_values, list) else [raw_values]
        if not values:
            raise ValueError("empty value list after Agent validation")
        for index, value in enumerate(values):
            if not isinstance(value, str) or not value or value in ("null", "~"):
                raise ValueError("invalid value after Agent validation")
            effective_match = "Glob" if match == "Equals" and ("*" in value or "?" in value) else match
            if match != "Equals" and ("*" in value or "?" in value):
                raise ValueError("wildcard with modifier after Agent validation")
            cpp_wide(value)
            predicates.append((field, case, value))
            instructions.append(effective_match)
            if index:
                instructions.append("And" if all_values else "Or")

    def append_selector(selector: object) -> None:
        if isinstance(selector, list):
            if not selector:
                raise ValueError("empty selector list after Agent validation")
            for index, item in enumerate(selector):
                append_selector(item)
                if index:
                    instructions.append("Or")
            return
        if not isinstance(selector, dict) or not selector:
            raise ValueError("keyword or empty selector after Agent validation")
        for index, field in enumerate(sorted(selector)):
            append_field(field, selector[field])
            if index:
                instructions.append("And")

    tokens = re.findall(r"\(|\)|[^\s()]+", detection["condition"])
    position = 0

    def take(expected: str | None = None) -> str:
        nonlocal position
        if position >= len(tokens):
            raise ValueError("incomplete condition after Agent validation")
        token = tokens[position]
        if expected is not None and token.lower() != expected:
            raise ValueError(f"expected {expected}, got {token}")
        position += 1
        return token

    def primary() -> None:
        if position < len(tokens) and tokens[position] == "(":
            take("(")
            or_expression()
            take(")")
            return
        word = take()
        if word.lower() in ("1", "all"):
            take("of")
            pattern = take()
            names = sorted(
                name for name in detection
                if name not in ("condition", "timeframe")
                and (pattern == "them" or (pattern.endswith("*") and name.startswith(pattern[:-1])))
            )
            if not names:
                raise ValueError("empty selector pattern after Agent validation")
            for index, name in enumerate(names):
                append_selector(detection[name])
                if index:
                    instructions.append("Or" if word.lower() == "1" else "And")
        else:
            append_selector(detection[word])

    def not_expression() -> None:
        if position < len(tokens) and tokens[position].lower() == "not":
            take("not")
            not_expression()
            instructions.append("Not")
        else:
            primary()

    def and_expression() -> None:
        not_expression()
        while position < len(tokens) and tokens[position].lower() == "and":
            take("and")
            not_expression()
            instructions.append("And")

    def or_expression() -> None:
        and_expression()
        while position < len(tokens) and tokens[position].lower() == "or":
            take("or")
            and_expression()
            instructions.append("Or")

    or_expression()
    if position != len(tokens):
        raise ValueError("unused condition tokens after Agent validation")
    depth = max_depth = consumed = 0
    for instruction in instructions:
        if instruction in ("Equals", "Contains", "StartsWith", "EndsWith", "Glob"):
            depth += 1
            consumed += 1
        elif instruction in ("And", "Or"):
            depth -= 1
        if depth < 1:
            raise ValueError("condition stack underflow")
        max_depth = max(max_depth, depth)
    if depth != 1 or consumed != len(predicates):
        raise ValueError("condition does not consume exactly its predicates")
    if len(predicates) > 4096 or len(instructions) > 8192 or max_depth > 65535:
        raise ValueError("rule exceeds detection rule structure limits")
    return CompiledRule(
        document, rule["id"], rule["title"], event,
        predicates, instructions, max_depth,
    )


def render(rules: list[CompiledRule], skipped: int, source_commit: str) -> tuple[str, str]:
    blocks = [
        BEGIN,
        f"    // Source: sigma_windows_policy.yml, SigmaHQ commit {source_commit} (DRL-1.1).",
        f"    // {len(rules)} single-event rules; {skipped} documents excluded by the Agent validator.",
        "    // A matching kernel event adapter must supply every referenced field before a rule is evaluated.",
        "",
    ]
    entries = []
    for rule in rules:
        name = f"Sigma{rule.document:04d}"
        title = rule.title.replace("\r", " ").replace("\n", " ")
        title = title.encode("ascii", "backslashreplace").decode("ascii")
        if not re.fullmatch(r"[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}", rule.rule_id):
            raise ValueError(f"Document {rule.document}: expected a 36-character GUID for the built-in rule ID")
        blocks.append(f"    // {rule.document}: {title} ({rule.rule_id})")
        blocks.append(f"    static constexpr FPredicate {name}Predicates[] = {{")
        for field, case, value in rule.predicates:
            blocks.append(
                f"        {{ EEventFieldType::{field}, "
                f"EEventCaseSensitivity::{case}, Literal({cpp_wide(value)}) }},"
            )
        blocks.append("    };")
        blocks.append(f"    static constexpr EOp {name}Condition[] = {{")
        for start in range(0, len(rule.instructions), 8):
            ops = ", ".join(f"EOp::{op}" for op in rule.instructions[start:start + 8])
            blocks.append(f"        {ops},")
        blocks.append("    };")
        blocks.append("")
        entries.append(
            f'        {{ decltype(FRule::Id)::FromLiteral(L"{rule.rule_id}"), EEventType::{rule.event}, '
            f"{name}Predicates, "
            f"{name}Condition, {rule.max_depth} }},"
        )
    blocks.append(END)
    return "\n".join(blocks), "\n".join(entries)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--agent", type=Path, default=DEFAULT_AGENT)
    args = parser.parse_args()
    source = args.source.resolve()
    output = args.output.resolve()
    agent = args.agent.resolve()
    source_text = source.read_text(encoding="utf-8")
    commit = re.search(r"^# Commit: ([0-9a-f]{40})$", source_text, re.M)
    if commit is None:
        raise ValueError("Sigma bundle does not identify its source commit")
    documents = list(yaml.load_all(source_text, Loader=yaml.BaseLoader))
    accepted = validator_accepted(agent, source, len(documents))
    agent_source = (ROOT / "Agent/Private/Rules.cpp").read_text(encoding="utf-8")
    fields = enum_map(agent_source, "EEventFieldType ResolveField", "EEventType ResolveEventType", "EEventFieldType")
    events = enum_map(agent_source, "EEventType ResolveEventType", "void AddField", "EEventType")
    rules = [convert_rule(index, documents[index - 1], fields, events) for index in sorted(accepted)]
    if len(rules) != len(accepted):
        raise ValueError("not all Agent-accepted rules were converted")

    text = output.read_text(encoding="utf-8")
    if text.count(BEGIN) != 1 or text.count(END) != 1:
        raise ValueError("Rule.cpp does not have exactly one generated section")
    before, remainder = text.split(BEGIN, 1)
    _, after = remainder.split(END, 1)
    generated, entries = render(rules, len(documents) - len(accepted), commit[1])
    text = before + generated + after
    matches = list(TABLE.finditer(text))
    if len(matches) != 1:
        raise ValueError("Rule.cpp must contain exactly one BuiltInRules array")
    table = "    static constexpr FRule BuiltInRules[] = {\n" + entries + "\n    };"
    text = text[:matches[0].start()] + table + text[matches[0].end():]
    output.write_text(text, encoding="utf-8", newline="\n")
    print(
        f"Generated {len(rules)} fixed rules; skipped {len(documents) - len(rules)}. "
        f"Predicates={sum(len(rule.predicates) for rule in rules)}, "
        f"instructions={sum(len(rule.instructions) for rule in rules)}, "
        f"max_stack={max(rule.max_depth for rule in rules)}"
    )


if __name__ == "__main__":
    main()
