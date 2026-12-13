"""Claude Code PreToolUse 훅: unreal-mcp 호출을 허용 목록으로 제한한다.

무기 에셋은 LyraTuner 툴(승인 대화상자 → 적용·저장)로만 바꾸게 하고,
set_properties·스크립트 실행 같은 우회 경로를 막는다.
설정 예시는 같은 폴더의 settings.example.json.

판정
- 허용(출력 없음 → 평소 권한 흐름): 허용 목록 툴셋, 읽기 툴
- 차단(deny): 무기 데이터 경로를 인자로 받는 쓰기 툴, 스크립트 실행 툴셋, 정체불명 호출
- 확인(ask): 그 밖의 unreal-mcp 툴(맵 편집 등, 매번 사람이 승인),
             셸에서 MCP HTTP(127.0.0.1:8000)를 직접 부르는 명령
"""

import json
import re
import sys

# 툴셋 전체를 허용.
ALLOWED_TOOLSETS = {
    "LyraTunerMCP.LyraTunerToolset",
    "AutomationTestToolset.AutomationTestToolset",
    "EditorToolset.LogsToolset",
}

# 툴셋 일부만 허용.
ALLOWED_TOOLS = {
    "EditorToolset.EditorAppToolset": {
        "StartPIE", "StopPIE", "IsPIERunning",
        "CaptureViewport", "CaptureEditorImage", "CaptureAssetImage",
        "OpenEditorForAsset",
    },
}

# 읽기 툴로 보는 이름 (GetX, get_x, IsX ...).
READ_TOOL = re.compile(r"^((get|list|find|search|describe|is)_|(Get|List|Find|Search|Describe|Is)[A-Z])")

# 이름만 읽기처럼 보여도 막는 툴셋.
BLOCKED_TOOLSETS = {
    "editor_toolset.toolsets.programmatic.ProgrammaticToolset",
}

UNREAL_TOP_LEVEL_ALLOWED = {
    "mcp__unreal-mcp__list_toolsets",
    "mcp__unreal-mcp__describe_toolset",
}

# 무기 수치가 사는 에셋. 인자에 이 경로가 들어간 쓰기 호출은 LyraTuner 경로로만.
WEAPON_DATA = re.compile(
    r"(/Weapons/|WeaponInstance|GE_Damage|GA_Weapon|InventoryFragment_SetStats|/ID_(Rifle|Pistol|Shotgun))",
    re.IGNORECASE)

MCP_HTTP = re.compile(r"(127\.0\.0\.1|localhost)\s*:\s*8000", re.IGNORECASE)


def decide(name, reason):
    print(json.dumps({
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": name,
            "permissionDecisionReason": reason,
        }
    }, ensure_ascii=True))
    sys.exit(0)


def split_tool(tool_input):
    toolset = tool_input.get("toolset_name") or ""
    tool = tool_input.get("tool_name") or ""
    # toolset_name 없이 "Toolset.Tool" 형태로 온 경우.
    if not toolset and "." in tool:
        toolset, tool = tool.rsplit(".", 1)
    # tool_name에 툴셋 접두사가 붙어 온 경우.
    if toolset and tool.startswith(toolset + "."):
        tool = tool[len(toolset) + 1:]
    return toolset, tool


def check_unreal(tool_name, tool_input):
    if tool_name in UNREAL_TOP_LEVEL_ALLOWED:
        return
    if tool_name != "mcp__unreal-mcp__call_tool":
        decide("deny", f"LyraTuner guard: {tool_name} is not on the allowlist.")

    toolset, tool = split_tool(tool_input)
    if not toolset:
        decide("deny", f"LyraTuner guard: top-level tool '{tool}' is not on the allowlist.")
    if toolset in BLOCKED_TOOLSETS:
        decide("deny", f"LyraTuner guard: {toolset} is blocked (script execution bypass).")
    if toolset in ALLOWED_TOOLSETS:
        return
    if tool in ALLOWED_TOOLS.get(toolset, set()):
        return
    if READ_TOOL.match(tool):
        return
    arguments = json.dumps(tool_input.get("arguments") or {}, ensure_ascii=False)
    if WEAPON_DATA.search(arguments):
        decide("deny",
               f"LyraTuner guard: {toolset}.{tool} targets weapon data. "
               "Change weapon values only through LyraTunerMCP.LyraTunerToolset "
               "(ProposeChange -> ApplyChange with editor approval).")
    decide("ask",
           f"LyraTuner guard: {toolset}.{tool} is outside the allowlist (e.g. level editing). "
           "Approve only if this call does not touch weapon tuning data.")


def check_shell(tool_input):
    command = tool_input.get("command") or ""
    if MCP_HTTP.search(command):
        decide("ask", "LyraTuner guard: this command calls the Unreal MCP HTTP endpoint directly, "
                      "bypassing the tool allowlist. Allow only for recording/diagnostics.")


def main():
    data = json.loads(sys.stdin.buffer.read().decode("utf-8") or "{}")
    tool_name = data.get("tool_name") or ""
    tool_input = data.get("tool_input") or {}
    if tool_name.startswith("mcp__unreal-mcp__"):
        check_unreal(tool_name, tool_input)
    elif tool_name in ("Bash", "PowerShell"):
        check_shell(tool_input)


if __name__ == "__main__":
    main()
