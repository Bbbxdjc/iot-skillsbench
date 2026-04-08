# Compile Eval Guide

This guide shows how to run compile evaluation in three modes:

1. Single task generation + compile eval
2. Batch generation + compile eval
3. Compile eval only for an existing output directory

Current scoped target:

- board: `arduino_nano_33_ble`
- framework: `Zephyr`

`compile_report.json` is written under each run directory.

## 1) Single Task + Compile Eval

Run generation and compile eval in one command:

```bash
python scripts/run_task_single.py --compile --task-file tasks/single/tmp_task.txt
```

Optional timeout override:

```bash
python scripts/run_task_single.py --compile --build-timeout 600 --task-file tasks/single/tmp_task.txt
```

## 2) Batch Run + Compile Eval

Run batch generation and compile eval for each task/run:

```bash
python scripts/batch_run.py -i tasks/level3/level3-ATmega2560-Arduino.txt --compile
```

Run selected tasks only:

```bash
python scripts/batch_run.py \
  -i tasks/level3/level3-ATmega2560-Arduino.txt \
  -t Safe_Box_with_display \
  --compile
```

With timeout override:

```bash
python scripts/batch_run.py \
  -i tasks/level3/level3-ATmega2560-Arduino.txt \
  --compile \
  --build-timeout 600
```

## 3) Compile Eval Only (Existing Output)

If code is already generated, evaluate compile without running the agent graph:

```bash
python scripts/run_compile_eval.py \
  --output-root "output/tasks-arduino_nano_33_ble-Zephyr/w_skills_skills-human-expert/gpt-5.3-codex/tmp_task/runs/2026-04-07_21-31-42/output" \
  --task-name tmp_task
```

Optional environment overrides:

```bash
python scripts/run_compile_eval.py \
  --output-root "<path-to-output-root>" \
  --task-name tmp_task \
  --zephyr-base "/opt/nordic/ncs/v2.7.0/zephyr" \
  --zephyr-setup-cmd "export PATH=/opt/nordic/ncs/toolchains/f8037e9b83/bin:$PATH; source /opt/nordic/ncs/v2.7.0/zephyr/zephyr-env.sh"
```

## Required Config (`config.yaml`)

Minimum recommended compile config:

```yaml
compile:
  enabled: true
  timeout_sec: 300
  max_log_chars: 12000
  llm_analysis_enabled: true
  llm_analysis_max_log_chars: 6000
  llm_analysis_timeout_sec: 60
  llm:
    name: "gpt-5.3-codex"
    temperature: 0.0
    api_base: "http://your-llm-endpoint"
    api_key_env: "OPENAI_API_KEY"
  zephyr:
    board_target: "arduino_nano_33_ble"
    west_cmd: "west"
    build_dirname: "build_compile"
    pristine: true
    zephyr_base: "/opt/nordic/ncs/v2.7.0/zephyr"
    zephyr_setup_cmd: "export PATH=/opt/nordic/ncs/toolchains/f8037e9b83/bin:$PATH; source /opt/nordic/ncs/v2.7.0/zephyr/zephyr-env.sh"
    shell_bin: "/bin/zsh"
```

## Report Contract

Each run generates:

- `judge`: compile verdict from build exit code only
- `analysis`: LLM structured failure analysis (schema-validated) for failed builds
- `logs`: tail of stdout/stderr

Verdict (`compile_pass`) is always determined by compiler exit code, never by LLM output.

## Separate Agent Control

- Code generation agent uses top-level `model.*`.
- Compile-failure analysis agent uses `compile.llm.*`.
- If `compile.llm.*` is not set, it falls back to top-level `model.*`.
