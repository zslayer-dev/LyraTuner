# Write/Edit 직후 텍스트 파일 줄 끝을 CRLF로 맞춘다(워크스페이스 LineEnd=local).
import json, os, sys

EXTS = {".md", ".json", ".jsonl", ".cpp", ".h", ".cs", ".py", ".txt", ".ini", ".uplugin", ".sh", ".yml", ".yaml"}

def main():
    try:
        data = json.load(sys.stdin)
        path = data.get("tool_input", {}).get("file_path", "")
        root = os.path.normcase(os.path.abspath(os.environ.get("CLAUDE_PROJECT_DIR", "")))
        full = os.path.normcase(os.path.abspath(path))
        if not path or not full.startswith(root + os.sep):
            return                      # 프로젝트 밖(스크래치패드·메모리 등)은 건드리지 않음
        if os.path.splitext(full)[1] not in EXTS:
            return                      # uasset 등 바이너리·모르는 확장자 제외
        with open(path, "rb") as f:
            raw = f.read()
        if b"\0" in raw:
            return                      # 바이너리로 보이면 제외
        fixed = raw.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        if fixed != raw:
            with open(path, "wb") as f:
                f.write(fixed)
    except Exception:
        pass                            # 실패해도 작업을 막지 않음

main()
sys.exit(0)
