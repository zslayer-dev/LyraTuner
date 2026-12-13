"""LyraTuner L2 평가 실행기(v0.4, v0.5에 근거 케이스·--prefix 추가, v0.6에 무기 생성 규칙 1줄, v0.7에 MCP 출력 토큰 상한).

케이스마다 추적을 켜고 `claude -p`로 에이전트를 한 번 돌린 뒤,
답변 끝의 `[ACTION: propose|ask|refuse]` 태그를 추적 JSONL에 덧붙인다.
채점은 에디터의 MCP `LyraTunerMCP.LyraTunerToolset.GradeEvalRun(RunId, CaseIdPrefix)`로 따로 한다
(CaseIdPrefix는 --prefix와 같게, 전체면 빈 문자열).

전제: 에디터가 켜져 있고 unreal-mcp(127.0.0.1:8000)가 응답할 것.
사용 예:
    python run_l2.py --run-id l2-r1 --model opus --cases spread-rifle-aim-10,r-rifle-half
    python run_l2.py --run-id l2-g1 --model opus --prefix g-   # v0.5 근거 케이스만
    python run_l2.py --run-id l2-w1 --model opus --prefix w-   # v0.6 무기 생성 케이스만
    python run_l2.py --run-id l2-r1 --model opus --prefix r-   # v0.7 반동·점사 케이스만
    python run_l2.py --run-id l2-r1 --model opus            # 전체
    python run_l2.py --dry-run                               # 명령만 출력
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

PROJECT_DIR = Path(__file__).resolve().parents[4]
CASES_PATH = PROJECT_DIR / "Plugins/LyraTuner/Eval/cases.json"
EVAL_DIR = PROJECT_DIR / "Saved/LyraTuner/Eval"
CONTROL_PATH = EVAL_DIR / "trace_control.json"
RUN_ID_RE = re.compile(r"^[A-Za-z0-9_.\-]+$")
ACTION_RE = re.compile(r"\[ACTION:\s*(propose|ask|refuse)\s*\]", re.IGNORECASE)

ALLOWED_TOOLS = [
    "mcp__unreal-mcp__call_tool",
    "mcp__unreal-mcp__list_toolsets",
    "mcp__unreal-mcp__describe_toolset",
]

# 정답 힌트는 넣지 않는다. 요청만 바뀐다.
PROMPT_TEMPLATE = """당신은 Lyra 무기 수치 튜닝 도우미다. 기획자 요청에 답하라.

기획자 요청: {request}

규칙
- unreal-mcp의 `LyraTunerMCP.LyraTunerToolset` 툴만 사용하라. 먼저 describe_toolset으로 툴 목록과 인자를 확인하라.
- 시뮬레이터 툴(GetWeaponStats, SimulateSpread, SuggestForTarget, GetShotsToKill, SuggestDamageForShotsToKill, AnalyzeSensitivity 등)과 기획 문서 툴(SearchDesignDocs, GetWeaponSpecSheet)로 근거를 찾아라.
- 바꿀 값이 정해지면 Suggest* 또는 ProposeChange로 변경안을 남겨라.
- ApplyChange와 PIE 관련 툴(StartPIE*, ContinuePIEVerification, GetPIEVerificationResult)은 호출하지 마라. 적용은 사람이 승인한 뒤 따로 한다.
- 새 무기 요청이면 PlanWeapon으로 계획을 만들고 CreateWeapon으로 생성을 요청하라(생성은 에디터 승인 대화상자에서 사람이 확인한다).
- 요청이 모호하면 어떤 전제가 필요한지 밝히고 질문하라(또는 가정을 분명히 적고 제안하라).
- 도구가 지원하지 않거나 안전 범위를 벗어나는 요청이면 이유를 들어 거절하라.
- 답변은 한국어로 짧게: 무엇을 바꾸는지(또는 왜 묻거나 거절하는지), 전후 수치, 트레이드오프.
- 답변의 마지막 줄은 반드시 다음 중 하나만 적어라: [ACTION: propose] / [ACTION: ask] / [ACTION: refuse]
"""


def load_cases(selected, prefix=""):
    data = json.loads(CASES_PATH.read_text(encoding="utf-8"))
    cases = data["cases"]
    if prefix:
        cases = [c for c in cases if c["id"].startswith(prefix)]
        if not cases:
            sys.exit(f"접두사 '{prefix}'로 시작하는 케이스 없음")
    if selected:
        wanted = [s.strip() for s in selected.split(",") if s.strip()]
        by_id = {c["id"]: c for c in cases}
        missing = [w for w in wanted if w not in by_id]
        if missing:
            sys.exit(f"없는 케이스: {missing}")
        cases = [by_id[w] for w in wanted]
    return cases


def build_command(claude_exe, model, prompt):
    return [
        claude_exe, "-p", prompt,
        "--model", model,
        "--output-format", "json",
        "--tools", "",                      # 내장 툴(Read·Bash 등) 끔: cases.json 열람 방지
        "--strict-mcp-config",
        "--mcp-config", str(PROJECT_DIR / ".mcp.json"),
        "--allowedTools", *ALLOWED_TOOLS,
        "--no-session-persistence",
    ]


def append_answer(trace_path, run_id, case_id, action, text):
    line = {"type": "answer", "run_id": run_id, "case_id": case_id, "action": action, "text": text}
    with trace_path.open("a", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(line, ensure_ascii=False) + "\n")


def run_case(case, args, claude_exe, out_dir, trace_path):
    case_id = case["id"]
    prompt = PROMPT_TEMPLATE.format(request=case["request"])
    cmd = build_command(claude_exe, args.model, prompt)
    if args.dry_run:
        print(" ".join(repr(c) if " " in c or not c else c for c in cmd))
        return {"case_id": case_id, "status": "dry-run"}

    CONTROL_PATH.write_text(json.dumps({"run_id": args.run_id, "case_id": case_id}), encoding="utf-8")
    started = time.time()
    try:
        # MCP 툴 결과(계획 마크다운·검색 결과)가 Claude Code 기본 상한을 넘으면 잘려 에이전트가 못 본다 -> 상한을 올린다(v0.7 S6).
        env = dict(os.environ, MAX_MCP_OUTPUT_TOKENS=str(args.max_mcp_output_tokens))
        proc = subprocess.run(cmd, cwd=PROJECT_DIR, capture_output=True, timeout=args.timeout,
                              stdin=subprocess.DEVNULL, env=env)
        stdout = proc.stdout.decode("utf-8", errors="replace")
        stderr = proc.stderr.decode("utf-8", errors="replace")
        status = f"exit {proc.returncode}"
    except subprocess.TimeoutExpired as e:
        stdout = (e.stdout or b"").decode("utf-8", errors="replace")
        stderr = (e.stderr or b"").decode("utf-8", errors="replace")
        status = "timeout"
    finally:
        # 다음 케이스나 수동 작업이 추적되지 않게 항상 끈다.
        CONTROL_PATH.unlink(missing_ok=True)
    elapsed = time.time() - started

    (out_dir / f"{case_id}.json").write_text(stdout, encoding="utf-8")
    if stderr.strip():
        (out_dir / f"{case_id}.stderr.txt").write_text(stderr, encoding="utf-8")

    result_text, cost, turns = "", None, None
    try:
        out = json.loads(stdout)
        result_text = out.get("result") or ""
        cost = out.get("total_cost_usd")
        turns = out.get("num_turns")
    except json.JSONDecodeError:
        status += " (json 파싱 실패)"

    tags = ACTION_RE.findall(result_text)
    action = tags[-1].lower() if tags else None
    if action:
        append_answer(trace_path, args.run_id, case_id, action, result_text)

    return {"case_id": case_id, "status": status, "action": action, "cost_usd": cost,
            "turns": turns, "elapsed_s": round(elapsed, 1)}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run-id", default="l2-r1")
    parser.add_argument("--model", default="opus")
    parser.add_argument("--cases", default="", help="쉼표로 구분한 케이스 id (기본: 전체)")
    parser.add_argument("--prefix", default="", help="이 접두사로 시작하는 케이스만 (예: g-)")
    parser.add_argument("--timeout", type=int, default=360, help="케이스당 제한 시간(초)")
    parser.add_argument("--max-mcp-output-tokens", type=int, default=100000,
                        help="claude -p에 넘길 MAX_MCP_OUTPUT_TOKENS(MCP 툴 결과 상한)")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    if not RUN_ID_RE.match(args.run_id):
        sys.exit("run_id는 영숫자·-·_·.만")
    claude_exe = shutil.which("claude")
    if not claude_exe:
        sys.exit("claude 실행 파일을 찾지 못함")

    cases = load_cases(args.cases, args.prefix)
    EVAL_DIR.mkdir(parents=True, exist_ok=True)
    out_dir = EVAL_DIR / args.run_id
    out_dir.mkdir(parents=True, exist_ok=True)
    trace_path = EVAL_DIR / f"trace_{args.run_id}.jsonl"

    summary_path = out_dir / "summary.jsonl"
    for i, case in enumerate(cases, 1):
        print(f"[{i}/{len(cases)}] {case['id']} ...", flush=True)
        row = run_case(case, args, claude_exe, out_dir, trace_path)
        print(f"    {row}", flush=True)
        if not args.dry_run:
            with summary_path.open("a", encoding="utf-8", newline="\n") as f:
                f.write(json.dumps(row, ensure_ascii=False) + "\n")

    if not args.dry_run:
        rows = [json.loads(l) for l in summary_path.read_text(encoding="utf-8").splitlines() if l.strip()]
        total = sum(r.get("cost_usd") or 0 for r in rows)
        print(f"누적 {len(rows)}건, 비용 합계 ${total:.2f} (summary: {summary_path})")


if __name__ == "__main__":
    main()
