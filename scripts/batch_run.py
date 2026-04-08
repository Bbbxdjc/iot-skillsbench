#!/usr/bin/env python3
"""Batch evaluation script for IoT agent.

Reads tasks from design_list-arduino.txt (separated by [labX_taskY])
and runs create_and_build for each task, outputting to iot_project/labX_taskY/
"""

import argparse
import json
import os
import re
import shutil
import sys
import traceback
from datetime import datetime
from pathlib import Path

from dotenv import load_dotenv

load_dotenv()

sys.path.insert(0, os.path.join(os.path.dirname(__file__), 'src'))

from src.config import load_config
from src.eval_compile import (
    ZephyrCompileOptions,
    evaluate_single_zephyr_compile,
    options_to_dict,
)
from src.graph import build_graph
from src.nodes import configure_auto_pin_mapping, configure_model, configure_registry


def parse_tasks(filepath: str) -> dict:
    def _parse_tasks_from_file(filepath: str) -> dict:
        """Parse tasks from design list file.

        Args:
            filepath: Path to design_list file

        Returns:
            Dict mapping task_id (e.g., 'lab1_task1') to task description
        """
        with open(filepath, 'r') as f:
            content = f.read()

        
        # pattern = r'\[(lab\d+_task\d+)\]'   # Split by [labX_taskY] markers
        pattern = r'\[([^\]]+)\]'   # Split by [anything] markers
        parts = re.split(pattern, content)

        tasks = {}
        # parts[0] is empty or content before first marker
        # then alternating: task_id, task_content, task_id, task_content, ...
        for i in range(1, len(parts), 2):
            task_id = parts[i]
            task_content = parts[i + 1].strip() if i + 1 < len(parts) else ""
            if task_content:
                tasks[task_id] = task_content

        return tasks
    
    def _parse_tasks_from_files(input_dir: str) -> dict:
        """Parse tasks from individual design.txt files in a directory.

        Args:
            input_dir: Directory containing subdirectories for each task, each with a design.txt
        Returns:
            Dict mapping task_id to task description
        """
        tasks = {}
        for task_id in sorted(os.listdir(input_dir)):
            task_dir = os.path.join(input_dir, task_id)
            if not os.path.isdir(task_dir):
                continue
            design_path = os.path.join(task_dir, f"{task_id}.txt")
            if os.path.exists(design_path):
                with open(design_path, "r") as f:
                    task_content = f.read().strip()
                    if task_content:
                        tasks[task_id] = task_content
                        print(f"📂 Loaded {task_id} from {design_path}")
                    else:
                        print(f"⚠️  Warning: {design_path} is empty")
            else:
                print(f"⚠️  Warning: No {task_id}.txt found in {task_dir}")
        return tasks
    
    if os.path.isdir(filepath):
        return _parse_tasks_from_files(filepath)
    else:
        return _parse_tasks_from_file(filepath)

def write_tasks_to_files(tasks: dict, output_base: str):
    """Write each task to a separate design.txt file in its own directory.

    Args:
        tasks: Dict mapping task_id to task description
        output_base: Base output directory
    """
    for task_id, task_content in tasks.items():
        task_dir = os.path.join(output_base, task_id)
        os.makedirs(task_dir, exist_ok=True)
        design_path = os.path.join(task_dir, f"{task_id}.txt")
        with open(design_path, "w") as f:
            f.write(task_content)
        print(f"📝 Task {task_id} written to {design_path}")


def _pick_zephyr_examples_overlay_and_prj(
    task_id: str,
    overlay_basename: str = "arduino_nano_33_ble.overlay",
) -> tuple[Path | None, Path | None]:
    """
    Locate overlay and prj.conf under repo reference Zephyr examples.

    Searches (same task_id as batch task section name):
      tasks/**/zephyr_examples/<task_id>/

    Expected files in the matched directory:
      arduino_nano_33_ble.overlay, prj.conf
    """
    root = Path("tasks")
    if not root.is_dir():
        return None, None

    task_dirs = [p for p in root.glob(f"**/zephyr_examples/{task_id}") if p.is_dir()]
    if not task_dirs:
        return None, None

    def dir_score(p: Path) -> tuple[int, float]:
        """Prefer dirs that have both files; tie-break by newest mtime among overlay/prj."""
        ov = p / overlay_basename
        prj = p / "prj.conf"
        has_both = ov.is_file() and prj.is_file()
        mt = 0.0
        if ov.is_file():
            mt = max(mt, ov.stat().st_mtime)
        if prj.is_file():
            mt = max(mt, prj.stat().st_mtime)
        return (1 if has_both else 0, mt)

    best = max(task_dirs, key=dir_score)
    overlay_path = best / overlay_basename
    prj_path = best / "prj.conf"
    overlay_src = overlay_path if overlay_path.is_file() else None
    prj_src = prj_path if prj_path.is_file() else None
    return overlay_src, prj_src


def _apply_overlay_prj_templates(run_dir: Path, task_id: str, framework: str) -> None:
    """Replace generated Zephyr template files with tasks/**/zephyr_examples reference overlay/prj when available."""
    if framework != "Zephyr":
        return

    output_root = run_dir / "output"
    if not output_root.exists():
        return

    overlay_src, prj_src = _pick_zephyr_examples_overlay_and_prj(task_id=task_id)
    if not overlay_src and not prj_src:
        print(
            f"  ℹ️ No zephyr_examples templates found for task '{task_id}' "
            f"(searched tasks/**/zephyr_examples/)."
        )
        return

    if overlay_src:
        overlay_dst = output_root / "arduino_nano_33_ble.overlay"
        shutil.copy2(overlay_src, overlay_dst)
        print(f"  🧩 Applied overlay template: {overlay_src} -> {overlay_dst}")

    if prj_src:
        prj_dst = output_root / "prj.conf"
        shutil.copy2(prj_src, prj_dst)
        print(f"  🧩 Applied prj template: {prj_src} -> {prj_dst}")


def _run_compile_eval_for_batch_task(
    *,
    task_id: str,
    run_dir: Path,
    board_name: str,
    framework: str,
    config,
    force_compile: bool = False,
    build_timeout_override: int | None = None,
) -> dict:
    """Run compile-only eval for a single batch task run."""
    compile_enabled = config.compile.enabled or force_compile
    if not compile_enabled:
        return {
            "compile_enabled": False,
            "compile_evaluated": False,
            "compile_pass": None,
            "failure_category": None,
            "summary_bucket": None,
            "report_path": None,
            "skip_reason": "compile disabled",
        }

    scope_ok = framework == "Zephyr" and board_name == "arduino_nano_33_ble"
    if scope_ok:
        timeout_sec = build_timeout_override or config.compile.timeout_sec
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
        print("\n--- Compile Evaluation (Zephyr) ---")
        print(f"  Options: {options_to_dict(options)}")
        result, report_path = evaluate_single_zephyr_compile(
            run_dir=run_dir,
            board=board_name,
            framework=framework,
            task_name=task_id,
            options=options,
        )
        verdict = "PASS" if result.success else "FAIL"
        print(f"  Compile verdict: {verdict} (exit_code={result.exit_code})")
        analysis_obj = result.analysis or result.analysis_fallback or {}
        failure_category = analysis_obj.get("failure_category") if not result.success else None
        summary_bucket = _bucket_failure_category(failure_category) if not result.success else None
        if not result.success:
            print(f"  Failure category: {failure_category}")
            print(f"  Root cause: {analysis_obj.get('root_cause_summary')}")
        print(f"  Compile report: {report_path}")
        return {
            "compile_enabled": True,
            "compile_evaluated": True,
            "compile_pass": result.success,
            "failure_category": failure_category,
            "summary_bucket": summary_bucket,
            "report_path": str(report_path),
            "skip_reason": None,
        }
    else:
        report_path = run_dir / "compile_report.json"
        skip_payload = {
            "schema_version": "1.0",
            "task_name": task_id,
            "framework": framework,
            "board": board_name,
            "judge": {
                "compile_pass": None,
                "skipped": True,
                "skip_reason": "compile-only currently scoped to Zephyr + arduino_nano_33_ble",
            },
            "evaluated_at": datetime.now().isoformat(),
        }
        report_path.write_text(json.dumps(skip_payload, indent=2), encoding="utf-8")
        print("\n--- Compile Evaluation (Skipped) ---")
        print("  Reason: compile-only currently scoped to Zephyr + arduino_nano_33_ble")
        print(f"  Compile report: {report_path}")
        return {
            "compile_enabled": True,
            "compile_evaluated": False,
            "compile_pass": None,
            "failure_category": None,
            "summary_bucket": None,
            "report_path": str(report_path),
            "skip_reason": "scope mismatch",
        }


def _bucket_failure_category(failure_category: str | None) -> str:
    """Map detailed failure category into requested summary buckets."""
    if not failure_category:
        return "other"
    fc = failure_category.lower().strip()
    if fc == "devicetree":
        return "dt"
    if fc == "kconfig":
        return "prj"
    if fc in {"api", "linker", "resource"}:
        return "code"
    return "other"


def _build_batch_summary(run_results: list[dict]) -> dict:
    """Aggregate pass/fail and error bucket counts for a batch run."""
    total_runs = len(run_results)
    generation_fail = sum(1 for r in run_results if not r.get("graph_success", False))
    compile_pass = sum(1 for r in run_results if r.get("compile_pass") is True)
    compile_fail = sum(1 for r in run_results if r.get("compile_pass") is False)
    compile_skipped = sum(1 for r in run_results if r.get("compile_evaluated") is False)

    dt_fail = sum(1 for r in run_results if r.get("summary_bucket") == "dt")
    prj_fail = sum(1 for r in run_results if r.get("summary_bucket") == "prj")
    code_fail = sum(1 for r in run_results if r.get("summary_bucket") == "code")
    other_fail = sum(1 for r in run_results if r.get("summary_bucket") == "other")

    return {
        "generated_at": datetime.now().isoformat(),
        "total_runs": total_runs,
        "pass_count": compile_pass,
        "fail_count": compile_fail + generation_fail,
        "generation_fail_count": generation_fail,
        "compile_fail_count": compile_fail,
        "compile_skipped_count": compile_skipped,
        "failure_breakdown": {
            "dt": dt_fail,
            "prj": prj_fail,
            "code": code_fail,
            "other": other_fail,
        },
        "run_results": run_results,
    }


def _write_batch_summary(output_dir: str, summary: dict) -> Path:
    """Write batch summary json under output directory."""
    summary_path = Path(output_dir) / "batch_summary.json"
    summary_path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
    return summary_path


def run_task(
    task_id: str,
    task_content: str,
    config,
    output_dir: str,
    force_compile: bool = False,
    build_timeout_override: int | None = None,
) -> dict:
    """Run a single task.

    Args:
        task_id: Task identifier (e.g., 'lab1_task1')
        task_content: Task description
        config: Configuration object
        input_dir: Input directory containing task definitions (e.g., 'tasks_arduino')
    """
    print(f"\n{'='*60}")
    print(f"🚀 Running {task_id}")
    print(f"{'='*60}")
    print(f"📝 Task: {task_content[:]}")
    
    # Task prefix: board and development framework
    board_name = config.input.board
    framework = config.input.framework
    task_prefix = f"Use board {board_name}, develop with {framework} framework.\n"
    print(f"📝 Task Prefix: {task_prefix}")

    # Create timestamped run directory under the task directory
    timestamp = datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
    run_dir = Path(output_dir) / task_id / "runs" / timestamp
    run_dir.mkdir(parents=True, exist_ok=True)

    # Run the graph
    try:
        configure_model(
            model_name=config.model.name,
            temperature=config.model.temperature,
            api_base=config.model.api_base,
            api_key_env=config.model.api_key_env,
        )
        configure_auto_pin_mapping(enabled=config.graph.auto_pin_mapping)

        configure_registry(skills_dir=config.graph.skills_dir)

        app = build_graph(
            use_skills=config.graph.use_skills,
            enable_diagram=config.graph.enable_diagram,
            enable_pin_mapper=config.graph.auto_pin_mapping,
        )

        inputs = {
            "requirements": task_prefix + task_content,
            "framework": framework,
            "task_name": task_id,
            "prompt_file": f"{task_id}.txt",
            "run_dir": str(run_dir),
            "messages": [],
            "debug_logs": [],
            "token_usage": [],
        }

        for event in app.stream(inputs):
            for node_name, output in event.items():
                print(f"--- Node: {node_name} ---")
                if node_name == "manager":
                    print(f"  Project: {output.get('project_name')}")
                    print(f"  Skills: {output.get('active_skills')}")
                elif node_name == "persist":
                    print(f"  {output.get('status_msg')}")

        _apply_overlay_prj_templates(
            run_dir=run_dir,
            task_id=task_id,
            framework=framework,
        )

        compile_info = _run_compile_eval_for_batch_task(
            task_id=task_id,
            run_dir=run_dir,
            board_name=board_name,
            framework=framework,
            config=config,
            force_compile=force_compile,
            build_timeout_override=build_timeout_override,
        )

        print(f"✅ {task_id} complete -> {run_dir}")
        return {
            "task_id": task_id,
            "run_dir": str(run_dir),
            "graph_success": True,
            **compile_info,
        }

    except Exception as e:
        print(f"❌ {task_id} failed: {e}")
        traceback.print_exc()
        return {
            "task_id": task_id,
            "run_dir": str(run_dir),
            "graph_success": False,
            "compile_enabled": False,
            "compile_evaluated": False,
            "compile_pass": None,
            "failure_category": None,
            "summary_bucket": None,
            "report_path": None,
            "skip_reason": f"generation failed: {e}",
        }



def log_config(output_dir: str, config):
    """Log config values to a YAML file in the output directory."""
    log_path = os.path.join(output_dir, "config.yaml")

    with open(log_path, "w") as f:
        f.write(f"# Batch Evaluation Config\n")
        f.write(f"generated: {datetime.now().isoformat()}\n\n")
        f.write(f"model: {config.model.name}\n")
        f.write(f"temperature: {config.model.temperature}\n")
        f.write(f"api_base: {config.model.api_base}\n")
        f.write(f"use_skills: {config.graph.use_skills}\n")
        f.write(f"skills_dir: {config.graph.skills_dir}\n")
        f.write(f"enable_diagram: {config.graph.enable_diagram}\n")
        f.write(f"auto_pin_mapping: {config.graph.auto_pin_mapping}\n")
        f.write(f"compile_enabled: {config.compile.enabled}\n")
        f.write(f"compile_timeout_sec: {config.compile.timeout_sec}\n")
        f.write(f"compile_llm_analysis_enabled: {config.compile.llm_analysis_enabled}\n")
        f.write(f"compile_llm_analysis_max_log_chars: {config.compile.llm_analysis_max_log_chars}\n")
        f.write(f"compile_llm_analysis_timeout_sec: {config.compile.llm_analysis_timeout_sec}\n")
        f.write(f"compile_llm_name: {config.compile.llm.name}\n")
        f.write(f"compile_llm_temperature: {config.compile.llm.temperature}\n")
        f.write(f"compile_llm_api_base: {config.compile.llm.api_base}\n")
        f.write(f"compile_llm_api_key_env: {config.compile.llm.api_key_env}\n")
        f.write(f"compile_zephyr_board_target: {config.compile.zephyr.board_target}\n")
        f.write(f"compile_zephyr_base: {config.compile.zephyr.zephyr_base}\n")
        f.write(f"compile_zephyr_setup_cmd: {config.compile.zephyr.zephyr_setup_cmd}\n")

    print(f"📝 Config logged to {log_path}")


def main():    
    parser = argparse.ArgumentParser(description="Batch evaluation for IoT agent")
    parser.add_argument(
        "--config", "-c",
        default="config.yaml",
        help="Config file (default: config.yaml)"
    )
    parser.add_argument(
        "--input", "-i",
        default="tasks_arduino.txt",
        help="Input task list file (default: tasks_arduino.txt)"
    )
    parser.add_argument(
        "--output", "-o",
        default=None,
        help="Output base directory (default: output/tasks-<board>-<framework>)"
    )
    parser.add_argument(
        "--tasks", "-t",
        nargs="*",
        help="Specific tasks to run (e.g., lab1_task1 lab2_task2). If not specified, runs all."
    )
    parser.add_argument(
        "--repeat", "-r",
        type=int,
        default=1,
        help="Number of times to repeat each task (default: 1)"
    )
    parser.add_argument(
        "--compile",
        action="store_true",
        help="Force compile-only eval for each run (scope: Zephyr + arduino_nano_33_ble).",
    )
    parser.add_argument(
        "--build-timeout",
        type=int,
        default=None,
        help="Optional compile timeout override in seconds.",
    )
    args = parser.parse_args()


    # Load configuration
    config = load_config(args.config)

    # Parse tasks
    tasks = parse_tasks(args.input)
    print(f"📋 Found {len(tasks)} tasks in {args.input}")

    # Filter tasks if specified
    if args.tasks:
        tasks = {k: v for k, v in tasks.items() if k in args.tasks}
        print(f"🎯 Running {len(tasks)} selected tasks: {list(tasks.keys())}")

    # Create output directory
    # output_dir = args.output

    # Output dir: default under root "output/" folder
    if args.output:
        base_name = args.output
    else:
        base_name = os.path.join("output", f"tasks-{config.input.board}-{config.input.framework}")
    if config.graph.use_skills:
        skills_dir_name = os.path.basename(config.graph.skills_dir.rstrip('/'))
        skill_suffix = f"w_skills_{skills_dir_name}"
    else:
        skill_suffix = "wo_skills"
    model_suffix = config.model.name
    output_dir = os.path.join(base_name, skill_suffix, model_suffix)
    # output_dir = base_name

    os.makedirs(output_dir, exist_ok=True)

    log_config(output_dir, config)

    # Run each task (with repetitions)
    total_runs = len(tasks) * args.repeat
    run_count = 0
    run_results: list[dict] = []
    for task_id, task_content in tasks.items():
        for rep in range(1, args.repeat + 1):
            run_count += 1
            rep_label = f" [Rep {rep}/{args.repeat}]" if args.repeat > 1 else ""
            print(f"\n📊 Run {run_count}/{total_runs}{rep_label}")
            result = run_task(
                task_id=task_id,
                task_content=task_content,
                config=config,
                output_dir=output_dir,
                force_compile=args.compile,
                build_timeout_override=args.build_timeout,
            )
            run_results.append(result)

    summary = _build_batch_summary(run_results)
    summary_path = _write_batch_summary(output_dir=output_dir, summary=summary)

    print(f"\n{'='*60}")
    print(f"🏁 Batch evaluation complete ({total_runs} total runs)")
    print(f"✅ Pass: {summary['pass_count']}")
    print(f"❌ Fail: {summary['fail_count']} (generation={summary['generation_fail_count']}, compile={summary['compile_fail_count']})")
    print(
        "🧾 Fail breakdown: "
        f"dt={summary['failure_breakdown']['dt']}, "
        f"prj={summary['failure_breakdown']['prj']}, "
        f"code={summary['failure_breakdown']['code']}, "
        f"other={summary['failure_breakdown']['other']}"
    )
    print(f"📝 Batch summary: {summary_path}")
    print(f"📁 Results in: {output_dir}/")
    print(f"{'='*60}")


if __name__ == "__main__":
    main()
