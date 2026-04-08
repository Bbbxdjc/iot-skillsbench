#!/usr/bin/env python3
"""Run compile-only evaluation for an existing generated output directory."""

import argparse
import sys
from pathlib import Path

try:
    from dotenv import load_dotenv
except ImportError:  # pragma: no cover - optional runtime dependency
    def load_dotenv(*_args, **_kwargs):
        return False


PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG_PATH = PROJECT_ROOT / "config.yaml"

load_dotenv(PROJECT_ROOT / ".env")

if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from src.config import load_config
from src.eval_compile import ZephyrCompileOptions, evaluate_single_zephyr_compile


def _infer_run_dir(output_root: Path) -> Path:
    """Infer run directory from output root path."""
    if output_root.name == "output":
        return output_root.parent
    return output_root


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Compile-only evaluation for an existing generated output directory."
    )
    parser.add_argument(
        "--output-root",
        required=True,
        help="Path to generated output root (typically .../runs/<timestamp>/output).",
    )
    parser.add_argument(
        "--run-dir",
        default=None,
        help="Optional directory to store compile_report.json (default: inferred from output-root).",
    )
    parser.add_argument(
        "--task-name",
        default="manual_compile_eval",
        help="Task name recorded in compile report (default: manual_compile_eval).",
    )
    parser.add_argument(
        "--board",
        default="arduino_nano_33_ble",
        help="Board name recorded in report (default: arduino_nano_33_ble).",
    )
    parser.add_argument(
        "--framework",
        default="Zephyr",
        choices=["Zephyr"],
        help="Framework for compile eval (currently only Zephyr).",
    )
    parser.add_argument(
        "--config",
        default=str(DEFAULT_CONFIG_PATH),
        help="Config file path for compile settings (default: config.yaml).",
    )
    parser.add_argument(
        "--build-timeout",
        type=int,
        default=None,
        help="Override compile timeout seconds.",
    )
    parser.add_argument(
        "--west-cmd",
        default=None,
        help="Override west command.",
    )
    parser.add_argument(
        "--zephyr-base",
        default=None,
        help="Override ZEPHYR_BASE path for west -z.",
    )
    parser.add_argument(
        "--zephyr-setup-cmd",
        default=None,
        help="Override shell setup command (e.g. source zephyr-env.sh).",
    )
    args = parser.parse_args()

    output_root = Path(args.output_root).resolve()
    if not output_root.exists():
        print(f"❌ output root does not exist: {output_root}")
        return 1

    run_dir = Path(args.run_dir).resolve() if args.run_dir else _infer_run_dir(output_root)
    run_dir.mkdir(parents=True, exist_ok=True)

    config = load_config(args.config)
    timeout_sec = args.build_timeout or config.compile.timeout_sec
    options = ZephyrCompileOptions(
        board_target=config.compile.zephyr.board_target,
        west_cmd=config.compile.zephyr.west_cmd,
        timeout_sec=timeout_sec,
        build_dirname=config.compile.zephyr.build_dirname,
        pristine=config.compile.zephyr.pristine,
        max_log_chars=config.compile.max_log_chars,
        llm_analysis_enabled=config.compile.llm_analysis_enabled,
        llm_analysis_max_log_chars=config.compile.llm_analysis_max_log_chars,
        llm_analysis_timeout_sec=config.compile.llm_analysis_timeout_sec,
        llm_model_name=config.compile.llm.name,
        llm_temperature=config.compile.llm.temperature,
        llm_api_base=config.compile.llm.api_base,
        llm_api_key_env=config.compile.llm.api_key_env,
        zephyr_base=config.compile.zephyr.zephyr_base,
        zephyr_setup_cmd=config.compile.zephyr.zephyr_setup_cmd,
        shell_bin=config.compile.zephyr.shell_bin,
    )

    if args.west_cmd:
        options = ZephyrCompileOptions(
            **{**options.__dict__, "west_cmd": args.west_cmd}
        )
    if args.zephyr_base is not None:
        options = ZephyrCompileOptions(
            **{**options.__dict__, "zephyr_base": args.zephyr_base}
        )
    if args.zephyr_setup_cmd is not None:
        options = ZephyrCompileOptions(
            **{**options.__dict__, "zephyr_setup_cmd": args.zephyr_setup_cmd}
        )

    print(f"📁 Output root: {output_root}")
    print(f"📁 Report dir: {run_dir}")
    print(f"🛠️  Running Zephyr compile eval...")

    result, report_path = evaluate_single_zephyr_compile(
        run_dir=run_dir,
        output_root=output_root,
        board=args.board,
        framework=args.framework,
        task_name=args.task_name,
        options=options,
    )

    verdict = "PASS" if result.success else "FAIL"
    print(f"✅ Compile verdict: {verdict} (exit_code={result.exit_code})")
    if not result.success:
        analysis_obj = result.analysis or result.analysis_fallback or {}
        print(f"📌 Failure category: {analysis_obj.get('failure_category')}")
        print(f"🧭 Reason: {analysis_obj.get('root_cause_summary')}")
    print(f"📝 Report: {report_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
