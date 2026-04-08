"""
Compile-only evaluation helpers for single-task runs.
"""

from __future__ import annotations

import json
import os
import shlex
import subprocess
import time
from dataclasses import asdict, dataclass
from datetime import datetime
from pathlib import Path
from typing import Any, Optional

try:
    from langchain_openai import ChatOpenAI
except ImportError:  # pragma: no cover - optional dependency for standalone runs
    ChatOpenAI = None  # type: ignore


@dataclass(frozen=True)
class ZephyrCompileOptions:
    """Runtime options for Zephyr compile-only evaluation."""

    board_target: str = "arduino_nano_33_ble"
    west_cmd: str = "west"
    timeout_sec: int = 300
    build_dirname: str = "build_compile"
    pristine: bool = True
    max_log_chars: int = 12000
    llm_analysis_enabled: bool = True
    llm_analysis_max_log_chars: int = 6000
    llm_analysis_timeout_sec: int = 60
    llm_model_name: str = "gpt-5.3-codex"
    llm_temperature: float = 0.0
    llm_api_base: Optional[str] = None
    llm_api_key_env: str = "OPENAI_API_KEY"
    zephyr_base: Optional[str] = None
    zephyr_setup_cmd: Optional[str] = None
    shell_bin: str = "/bin/zsh"


@dataclass(frozen=True)
class CompileEvalResult:
    """Normalized compile evaluation result."""

    success: bool
    exit_code: int
    duration_ms: int
    command: list[str]
    output_root: str
    build_dir: str
    stdout_tail: str
    stderr_tail: str
    analysis: Optional[dict[str, Any]]
    analysis_fallback: Optional[dict[str, Any]]
    evaluated_at: str


ALLOWED_FAILURE_CATEGORIES = {
    "kconfig",
    "devicetree",
    "api",
    "linker",
    "toolchain",
    "resource",
    "other",
}

FAILURE_ANALYSIS_JSON_SCHEMA: dict[str, Any] = {
    "type": "object",
    "required": [
        "failure_category",
        "root_cause_summary",
        "evidence",
        "fix_suggestions",
        "confidence",
    ],
    "properties": {
        "failure_category": {
            "type": "string",
            "enum": sorted(ALLOWED_FAILURE_CATEGORIES),
        },
        "root_cause_summary": {"type": "string"},
        "evidence": {
            "type": "array",
            "minItems": 1,
            "maxItems": 3,
            "items": {"type": "string"},
        },
        "fix_suggestions": {
            "type": "array",
            "minItems": 1,
            "maxItems": 3,
            "items": {"type": "string"},
        },
        "confidence": {"type": "number"},
    },
    "additionalProperties": False,
}


def _tail_text(text: str, max_chars: int) -> str:
    """Keep only trailing chars for stable report size."""
    if max_chars <= 0:
        return ""
    return text[-max_chars:] if len(text) > max_chars else text


def _coerce_llm_text(content: Any) -> str:
    """Coerce LLM response content into plain text."""
    if content is None:
        return ""
    if isinstance(content, str):
        return content
    if isinstance(content, list):
        parts = []
        for item in content:
            if isinstance(item, str):
                parts.append(item)
            elif isinstance(item, dict):
                txt = item.get("text") or item.get("content") or item.get("output_text")
                if txt:
                    parts.append(_coerce_llm_text(txt))
            else:
                parts.append(str(item))
        return "\n".join(p for p in parts if p)
    if isinstance(content, dict):
        txt = content.get("text") or content.get("content") or content.get("output_text")
        if txt:
            return _coerce_llm_text(txt)
        return json.dumps(content, ensure_ascii=False)
    return str(content)


def _extract_json_object(raw_text: str) -> dict[str, Any]:
    """Extract a JSON object from raw text or fenced block."""
    text = raw_text.strip()
    if text.startswith("```"):
        fence_start = text.find("{")
        fence_end = text.rfind("}")
        if fence_start >= 0 and fence_end >= fence_start:
            text = text[fence_start:fence_end + 1]
    return json.loads(text)


def _validate_failure_analysis(payload: dict[str, Any]) -> tuple[bool, Optional[str]]:
    """Validate payload against fixed schema contract."""
    required = FAILURE_ANALYSIS_JSON_SCHEMA["required"]
    for key in required:
        if key not in payload:
            return False, f"Missing required field: {key}"

    category = payload.get("failure_category")
    if category not in ALLOWED_FAILURE_CATEGORIES:
        return False, "failure_category must be one of allowed enum values."

    if not isinstance(payload.get("root_cause_summary"), str) or not payload["root_cause_summary"].strip():
        return False, "root_cause_summary must be non-empty string."

    evidence = payload.get("evidence")
    if not isinstance(evidence, list) or not (1 <= len(evidence) <= 3) or not all(isinstance(x, str) and x.strip() for x in evidence):
        return False, "evidence must be a 1-3 length string list."

    fixes = payload.get("fix_suggestions")
    if not isinstance(fixes, list) or not (1 <= len(fixes) <= 3) or not all(isinstance(x, str) and x.strip() for x in fixes):
        return False, "fix_suggestions must be a 1-3 length string list."

    confidence = payload.get("confidence")
    if not isinstance(confidence, (int, float)):
        return False, "confidence must be numeric."
    if confidence < 0 or confidence > 1:
        return False, "confidence must be in [0, 1]."

    unknown_keys = set(payload.keys()) - set(required)
    if unknown_keys:
        return False, f"Unknown fields found: {sorted(unknown_keys)}"

    return True, None


def _fallback_failure_analysis(reason: str, stdout_tail: str, stderr_tail: str) -> dict[str, Any]:
    """Fallback analysis when LLM analysis fails."""
    combined = (stderr_tail or stdout_tail).strip()
    evidence = [combined[-500:].strip() or "No log evidence available."]
    return {
        "failure_category": "other",
        "root_cause_summary": f"LLM analysis unavailable: {reason}",
        "evidence": evidence[:1],
        "fix_suggestions": [
            "Re-run compile in a stable environment and inspect complete logs.",
            "Verify toolchain and workspace setup before code-level debugging.",
        ],
        "confidence": 0.0,
    }


def _llm_failure_analysis(
    *,
    options: ZephyrCompileOptions,
    task_name: str,
    board: str,
    framework: str,
    command: list[str],
    stdout_tail: str,
    stderr_tail: str,
) -> tuple[Optional[dict[str, Any]], Optional[dict[str, Any]]]:
    """Return (analysis, fallback) where analysis is validated LLM JSON."""
    if not options.llm_analysis_enabled:
        fallback = _fallback_failure_analysis(
            reason="llm_analysis_enabled=false",
            stdout_tail=stdout_tail,
            stderr_tail=stderr_tail,
        )
        return None, fallback

    if ChatOpenAI is None:
        fallback = _fallback_failure_analysis(
            reason="langchain_openai is not installed",
            stdout_tail=stdout_tail,
            stderr_tail=stderr_tail,
        )
        return None, fallback

    api_key = os.environ.get(options.llm_api_key_env) or os.environ.get("OPENROUTER_API_KEY")
    if not api_key:
        fallback = _fallback_failure_analysis(
            reason=f"missing API key in {options.llm_api_key_env}/OPENROUTER_API_KEY",
            stdout_tail=stdout_tail,
            stderr_tail=stderr_tail,
        )
        return None, fallback

    log_excerpt = _tail_text(f"{stdout_tail}\n{stderr_tail}", options.llm_analysis_max_log_chars)
    llm = ChatOpenAI(
        model=options.llm_model_name,
        openai_api_key=api_key,
        openai_api_base=options.llm_api_base,
        temperature=options.llm_temperature,
        timeout=options.llm_analysis_timeout_sec,
    )
    system_prompt = (
        "You are a build-failure analyst for embedded systems.\n"
        "Return ONLY one JSON object that strictly follows this schema:\n"
        f"{json.dumps(FAILURE_ANALYSIS_JSON_SCHEMA, ensure_ascii=False)}\n"
        "Do not include markdown fences or extra keys.\n"
        "\n"
        "failure_category rules (pick the single best match):\n"
        "- api: Wrong C usage of Zephyr APIs or devicetree helper macros for the target version "
        "(e.g. wrong number of arguments to ADC_DT_SPEC_GET_BY_IDX / other DT_* macros, "
        "referencing a phandle/property path that does not exist because the application chose "
        "an invalid DT node or invented a non-existent zephyr_user binding). "
        "Typical signals: C preprocessor expansion errors, macro arity errors, "
        "'undeclared' in application .c after DT expansion, version-mismatched API.\n"
        "- devicetree: Devicetree source/overlay processing itself is wrong or incomplete as DTS "
        "(dtc/gen_defines errors, invalid property types, overlay fails to merge, missing required "
        "board node when the fix belongs in .overlay/.dts, wrong pinctrl/adc node enablement "
        "that is clearly a DTS configuration issue rather than a mistaken macro call in C).\n"
        "- kconfig: prj.conf / Kconfig symbols, missing CONFIG_*, conflicting options.\n"
        "- linker: undefined references, section/layout errors at link time.\n"
        "- toolchain: compiler not found, incompatible flags, environment/SDK path issues.\n"
        "- resource: RAM/flash overflow, partition too small.\n"
        "- other: does not fit above.\n"
        "When logs show both a macro/API mistake in application code and a DT mention, prefer api."
    )
    user_prompt = (
        f"Task: {task_name}\n"
        f"Framework: {framework}\n"
        f"Board: {board}\n"
        f"Command: {' '.join(command)}\n"
        "Build logs (tail):\n"
        f"{log_excerpt}\n"
    )
    try:
        response = llm.invoke([("system", system_prompt), ("user", user_prompt)])
        raw_text = _coerce_llm_text(getattr(response, "content", ""))
        payload = _extract_json_object(raw_text)
        ok, err = _validate_failure_analysis(payload)
        if ok:
            return payload, None
        fallback = _fallback_failure_analysis(
            reason=f"invalid LLM schema output: {err}",
            stdout_tail=stdout_tail,
            stderr_tail=stderr_tail,
        )
        return None, fallback
    except Exception as exc:  # pylint: disable=broad-except
        fallback = _fallback_failure_analysis(
            reason=f"LLM invocation failed: {exc}",
            stdout_tail=stdout_tail,
            stderr_tail=stderr_tail,
        )
        return None, fallback


def run_zephyr_compile(
    output_root: Path,
    options: ZephyrCompileOptions,
    *,
    task_name: str = "unknown_task",
    board: str = "unknown_board",
    framework: str = "Zephyr",
) -> CompileEvalResult:
    """Run Zephyr build command and return normalized result."""
    output_root = output_root.resolve()
    build_dir = output_root / options.build_dirname
    zephyr_base = options.zephyr_base or os.environ.get("ZEPHYR_BASE")
    command = [options.west_cmd]
    if zephyr_base:
        command.extend(["-z", zephyr_base])
    command.extend(
        [
            "build",
            "-b",
            options.board_target,
            str(output_root),
            "-d",
            str(build_dir),
        ]
    )
    if options.pristine:
        command.extend(["-p", "always"])

    start = time.time()
    try:
        run_kwargs = {
            "capture_output": True,
            "text": True,
            "timeout": options.timeout_sec,
            "check": False,
        }
        if zephyr_base:
            run_kwargs["env"] = {**os.environ, "ZEPHYR_BASE": zephyr_base}

        if options.zephyr_setup_cmd:
            quoted = " ".join(shlex.quote(part) for part in command)
            shell_cmd = f"{options.zephyr_setup_cmd}; {quoted}"
            proc = subprocess.run(
                [options.shell_bin, "-l", "-c", shell_cmd],
                **run_kwargs,
            )
        else:
            proc = subprocess.run(
                command,
                **run_kwargs,
            )
        exit_code = proc.returncode
        stdout_raw = proc.stdout or ""
        stderr_raw = proc.stderr or ""
    except FileNotFoundError as exc:
        exit_code = 127
        stdout_raw = ""
        stderr_raw = f"Command not found: {options.west_cmd}. Details: {exc}"
    except subprocess.TimeoutExpired as exc:
        exit_code = 124
        stdout_raw = exc.stdout or ""
        stderr_raw = (exc.stderr or "") + f"\nBuild timed out after {options.timeout_sec}s."
    duration_ms = int((time.time() - start) * 1000)

    stdout_tail = _tail_text(stdout_raw, options.max_log_chars)
    stderr_tail = _tail_text(stderr_raw, options.max_log_chars)

    analysis: Optional[dict[str, Any]] = None
    analysis_fallback: Optional[dict[str, Any]] = None
    if exit_code != 0:
        analysis, analysis_fallback = _llm_failure_analysis(
            options=options,
            task_name=task_name,
            board=board,
            framework=framework,
            command=command,
            stderr_tail=stderr_tail,
            stdout_tail=stdout_tail,
        )

    return CompileEvalResult(
        success=exit_code == 0,
        exit_code=exit_code,
        duration_ms=duration_ms,
        command=command,
        output_root=str(output_root),
        build_dir=str(build_dir),
        stdout_tail=stdout_tail,
        stderr_tail=stderr_tail,
        analysis=analysis,
        analysis_fallback=analysis_fallback,
        evaluated_at=datetime.now().isoformat(),
    )


def write_compile_report(
    *,
    run_dir: Path,
    board: str,
    framework: str,
    task_name: str,
    result: CompileEvalResult,
) -> Path:
    """Persist compile evaluation report."""
    report_path = run_dir / "compile_report.json"
    payload = {
        "schema_version": "1.0",
        "task_name": task_name,
        "framework": framework,
        "board": board,
        "judge": {
            "compile_pass": result.success,
            "exit_code": result.exit_code,
            "duration_ms": result.duration_ms,
            "command": result.command,
            "output_root": result.output_root,
            "build_dir": result.build_dir,
        },
        "analysis": {
            "schema_version": "1.0",
            "source": "none" if result.success else ("llm" if result.analysis else "fallback"),
            "schema": FAILURE_ANALYSIS_JSON_SCHEMA,
            "result": (result.analysis if result.analysis else result.analysis_fallback) if not result.success else None,
            "fallback_used": (result.analysis is None and not result.success),
        },
        "logs": {
            "stdout_tail": result.stdout_tail,
            "stderr_tail": result.stderr_tail,
        },
        "acceptance": {
            "verdict_from_compiler_only": True,
            "llm_used_for_verdict": False,
            "failure_has_category": bool(
                result.success
                or (result.analysis or result.analysis_fallback or {}).get("failure_category")
            ),
        },
        "evaluated_at": result.evaluated_at,
    }
    report_path.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    return report_path


def evaluate_single_zephyr_compile(
    *,
    run_dir: Path,
    board: str,
    framework: str,
    task_name: str,
    options: ZephyrCompileOptions,
    output_root: Optional[Path] = None,
) -> tuple[CompileEvalResult, Path]:
    """Evaluate compile-only for one generated single-task run."""
    effective_output_root = output_root or (run_dir / "output")
    result = run_zephyr_compile(
        output_root=effective_output_root,
        options=options,
        task_name=task_name,
        board=board,
        framework=framework,
    )
    report = write_compile_report(
        run_dir=run_dir,
        board=board,
        framework=framework,
        task_name=task_name,
        result=result,
    )
    return result, report


def options_to_dict(options: ZephyrCompileOptions) -> dict:
    """Utility helper for debug printing."""
    return asdict(options)
