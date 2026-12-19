# LyraTuner

> **UE 5.8 Lyra 무기 수치를 C++ 시뮬레이터로 탐색하고, 에디터 승인 뒤 데디 서버 PIE에서 발 단위로 실측 검증하는 에디터 도구입니다.** (v0.7, 개인 프로젝트)

[핵심 코드 위치](#핵심-코드-위치) · [핵심 수치](#핵심-수치-2026-12-12-녹화-실행) · [시연 GIF](#시연-gif) · [구조](#구조) · [상세 설계 근거](Docs/Design.md) · [설치 및 사용 방법](#설치-및-사용-방법)

[![전체 영상 4분 58초: 자연어 목표 -> C++ 시뮬레이터 탐색 -> 사람 승인 -> 데디 서버 PIE 검증 (클릭하면 YouTube)](Docs/media/v6_thumb.jpg)](https://youtu.be/ZQ11kVMfMOg)

> **전체 시연 영상 (4분 58초, v0.1 → v0.7 개발 순서 · YouTube 챕터 포함)**: 위 이미지를 누르면 재생됩니다. 기획자와 Claude(Claude Code, Opus)의 실제 대화, 에디터 승인 대화상자('예'/'아니오' 직접 클릭), 데디 서버 PIE(60fps) 실측을 화면 전환으로 보여 줍니다. 대기 구간만 배속했고 대화와 측정값은 실행 그대로입니다.

- **왜 만들었나**: 기획자의 목표는 "조준 15발째 퍼짐 30% 감소" 같은 결과 숫자지만, 무기 에셋에는 heat·배율·커브 같은 간접 파라미터가 들어 있어 시행착오가 반복됩니다. 목표 해석은 Claude(MCP)에 맡기고, 값 탐색·안전 범위 검사·PIE 실측은 C++ 플러그인에서 처리하도록 나눴습니다. 에셋 변경은 에디터 승인 창에서 사람이 직접 결정합니다.
- **왜 Lyra 위에서**: Epic의 표준 샘플 Lyra(GAS·모듈형 게임플레이)를 원본 수정 없이 플러그인으로 확장했습니다. 기존 코드베이스를 건드리지 않고 플러그인으로 붙이는 실무 방식을 따랐고, 공개 샘플이라 같은 환경에서 재현할 수 있습니다. 시뮬레이터 구현은 Lyra 무기 로직 기준이지만, 탐색·승인·실측 구조 자체는 다른 프로젝트에도 옮길 수 있습니다.
- **설치**: Lyra Starter Game(UE 5.8) 프로젝트의 `Plugins/LyraTuner/`에 이 저장소를 넣고 빌드합니다. Lyra 본체와 에셋은 포함하지 않습니다([설치 및 사용 방법](#설치-및-사용-방법)).

---

## 핵심 코드 위치

C++ 소스 125개 중 핵심 흐름을 보여 주는 대표 파일 5묶음입니다.

| 순서 | 영역 | 핵심 파일 · 함수 | 확인 포인트 |
|---:|---|---|---|
| 1 | **시뮬레이터 · 탐색** | [`TunerSpreadSim.cpp`](Source/LyraTunerEditor/Private/TunerSpreadSim.cpp) `Simulate`<br>[`TunerTargetSearch.cpp`](Source/LyraTunerEditor/Private/TunerTargetSearch.cpp) `SearchParam` | Lyra `ULyraRangedWeaponInstance`의 틱·발사 순서를 리플렉션으로 재구현. 41점 격자 → 이분 탐색 → 0.01 반올림 재확인 |
| 2 | **변경안 · 사람 승인** | [`TunerChangeOps.cpp`](Source/LyraTunerEditor/Private/TunerChangeOps.cpp)<br>[`TunerApproval.cpp`](Source/LyraTunerEditor/Private/TunerApproval.cpp) | 적용 직전 `OldValue` 재검증, 에디터 모달 승인 창을 C++에서 강제(어느 MCP 클라이언트가 불러도 우회 불가) |
| 3 | **PIE 자동 사격 · 비교** | [`TunerPIEDriver.cpp`](Source/LyraTunerEditor/Private/PIE/TunerPIEDriver.cpp) `FRunner`<br>[`TunerPIECompare.cpp`](Source/LyraTunerEditor/Private/PIE/TunerPIECompare.cpp) · [`TunerPIERecoilCompare.cpp`](Source/LyraTunerEditor/Private/PIE/TunerPIERecoilCompare.cpp) | Play As Client(데디 서버, 고정 60fps)에서 무기 지급 → 입력 주입 사격 → 실측 시각을 시뮬레이터에 재생해 발별 비교 |
| 4 | **원본 무수정 반동 · 점사** | [`TunerCombatSubsystem.cpp`](Source/LyraTunerRuntime/Private/TunerCombatSubsystem.cpp) `OnAbilityCommitted`·`Tick`·`TickBurst`<br>[`TunerRecoilModel.cpp`](Source/LyraTunerRuntime/Private/TunerRecoilModel.cpp) · [`TunerBurstGate.cpp`](Source/LyraTunerRuntime/Private/TunerBurstGate.cpp) | `LYRAGAME_API` 미노출 제약 때문에 LyraGame 비링크. GAS 커밋·종료 콜백과 AssetTags 차단으로 바깥에서 반동·점사 부착 |
| 5 | **무기 생성 · 검증기** | [`TunerWeaponCreate.cpp`](Source/LyraTunerEditor/Private/TunerWeaponCreate.cpp) `CreateWeapon`<br>[`TunerWeaponValidate.cpp`](Source/LyraTunerEditor/Private/TunerWeaponValidate.cpp) `ValidateWeaponGraph` | 계획 재검사 → 승인 → `AdvancedCopy` · 상속 `GE_Damage` 재연결 → 실패 시 파일·p4 add 정리, 의존성 그래프 7규칙 검증 |

<details><summary>추가 핵심 코드 (문서 검색·근거 확인 · 규칙 기반 평가 · MCP 툴 래퍼)</summary>

- **기획 문서 검색 · 출처 검증 · 제원 표 검사**: [`TunerDesignDocs.cpp`](Source/LyraTunerEditor/Private/TunerDesignDocs.cpp) `Search` (BM25 + 한글 바이그램 + NoMatch), [`TunerGrounding.cpp`](Source/LyraTunerEditor/Private/TunerGrounding.cpp) `ResolveSources`·`CheckSpecs`
- **에이전트 규칙 기반 평가 · 호출 추적**: [`TunerEval.cpp`](Source/LyraTunerEditor/Private/TunerEval.cpp) `GradeCase` (기본 9 + 근거 7 + 무기 6규칙), [`TunerEvalTrace.cpp`](Source/LyraTunerEditor/Private/TunerEvalTrace.cpp)
- **얇은 MCP 툴셋 래퍼 (25개)**: [`LyraTunerToolset.h`](Source/LyraTunerMCP/Private/LyraTunerToolset.h), [`LyraTunerToolset.cpp`](Source/LyraTunerMCP/Private/LyraTunerToolset.cpp)
- **허용 목록 PreToolUse 훅**: [`Tools/ClaudeCode/unreal_mcp_guard.py`](Tools/ClaudeCode/unreal_mcp_guard.py)

</details>

---

## 핵심 수치 (2026-12-12 녹화 실행)

| 확인한 것 | 결과 |
|---|---|
| 탄퍼짐: 라이플 조준 15발, 같은 PIE에서 승인 전후 (반동 끔) | 조준 배율 0.65 → 0.45, 15발째 3.850° → 2.665° (−30.8%), 2~15발 시뮬 = 실측 (판정 허용 0.01°, 표시 정밀도 0.001°에서 **차이 0**) |
| 처치 발 수: 데미지 12 → 20 승인 전후 (탄퍼짐·반동 끔, 스폰 무적 대기) | 6m 9발 → **5발 = 예측** |
| Lyra 원본 버그: 회복 지연(`SpreadRecoveryCooldownDelay`) | 0.2초와 1.0초의 매 프레임 heat 차이 **0** → 값이 무시됨을 실제 게임에서 재현 |
| 기획 문서 근거 + 사람 거절 | 설정서 v2 목표로 변경안 → 사람이 '아니오' → 에셋 0.80 그대로(다시 읽어 확인) |
| 말로 새 무기 생성 (권총 기반 `Osprey`) | 에셋 9개 복제 + 검증 7규칙 통과, 6m 처치 예측 3발 = 실측 3발 |
| 반동: 라이플 수직 킥 0.45 → 0.24 승인 전후 (탄퍼짐 끔) | 10발 누적 4.63° → 2.47°, 시뮬 = 클라 = 데디 서버 발별 최대 **0.0027°** (허용 0.01°) |
| 점사: 3점사 무기 생성 (`Scorpion`) | 9발 = 3점사 × 3, 점사 1회 0.567초 = 시뮬, 반동 발별 최대 **0.0025°** |
| 에이전트 평가 (실제 Claude 실행을 규칙으로 채점) | L2 **20/20**(첫 채점 19/20 → 기준 조정 재채점), 근거 케이스 **10/11**(첫 채점 9/11), 무기 생성 **6/6** |
| 기획 문서 검색 (가상 자료 20개, 질의 24개) | Recall@5 **1.000**, NoMatch **24/24** |
| 자동화 테스트 (`LyraTuner.`) | **182개** 통과 (12-12 181개 + 반동 서버 기록 순서 테스트 1개 추가) |

---

## 시연 GIF

영상(4분 58초)에서 잘라낸 핵심 장면입니다. 측정마다 대상 효과만 켜서 격리했습니다(탄퍼짐 측정은 반동·점사 끔, 반동·점사 측정은 탄퍼짐 끔, 처치 측정은 둘 다 끄고 스폰 무적 `Gameplay.DamageImmunity` 해제 뒤 사격).

### 대표 장면 3개

**1. 탄퍼짐 (v0.1~v0.3)** — 사람 승인 → 같은 PIE에서 2차 사격 → 2~15발 예측 = 실측

![v0.1~v0.3: 승인 대화상자 -> 2차 사격(조준 배율 0.45) -> 발별 오차 0](Docs/media/v6_01_spread.gif)

**2. 말로 새 무기 생성 (v0.6)** — 계획 → 승인 → 콘텐츠 브라우저에 에셋 9개 복제·검증 → 6m 처치 3발 실측

![v0.6: Osprey 생성 승인 -> 콘텐츠 브라우저 -> 6m 처치 3발](Docs/media/v6_05_create.gif)

**3. 반동 추가·튜닝 (v0.7)** — Lyra에 없는 반동을 원본 수정 없이 추가 → 시뮬 = 클라 = 데디 서버(최대 0.0027°)

![v0.7: 수직 반동 0.24 승인 뒤 2차 연사 -> 시뮬 = 클라 = 데디 서버](Docs/media/v6_06_recoil.gif)

<details><summary>나머지 시연 GIF · 비교 그래프 6개 보기 (데미지 · 원본 버그 · 근거 거절 · 반동 그래프 · 점사 무기)</summary>

**데미지 (v0.3)** — 12 → 20 승인 뒤 6m 처치 9발 → 5발 (예측 = 실측)

![v0.3: 데미지 12 -> 20 승인 뒤 2차 처치, 예측 = 실측](Docs/media/v6_02_damage.gif)

**Lyra 원본 버그 재현 (v0.3)** — 회복 지연 0.2초 vs 1.0초 두 번 사격 → 매 프레임 heat 차이 0

![v0.3: 회복 지연 0.2초 vs 1.0초 두 번 사격 -> heat 차이 0](Docs/media/v6_03_bug.gif)

![회복 지연 버그 재현 그래프: 두 실행의 heat 곡선이 완전히 겹침](Docs/media/v3_delay_bug.png)

**기획 문서 근거 + 사람 거절 (v0.5)** — 승인 대화상자에서 '아니오' → 에셋 0.80 유지 확인

![v0.5: 승인 대화상자에서 '아니오' -> 에셋을 다시 읽어 0.80 그대로 확인](Docs/media/v6_04_rag_reject.gif)

**반동 시뮬 vs 실측 그래프 (v0.7)** — 승인 전(0.45)·후(0.24) 모두 시뮬 예측과 실측이 겹침

![라이플 반동: 시뮬 예측(굵은 선)과 PIE 실측(점선)이 승인 전(0.45)·후(0.24) 모두 겹침](Docs/media/v3_recoil_overlay.png)

**3점사 무기 생성 (v0.7)** — `Scorpion` 생성 → 3점사 × 3, 1회 0.567초 = 시뮬

![v0.7: Scorpion 생성 -> 콘텐츠 브라우저 -> 3점사 × 3](Docs/media/v6_07_burst.gif)

</details>

---

## 구조

```mermaid
flowchart LR
    D(["기획자"]) -->|"자연어 목표"| C["Claude Code"]
    H["PreToolUse 훅<br/>허용 목록"] -. "우회 쓰기 차단" .- C

    subgraph Plugin["LyraTuner 플러그인 (C++, LyraGame 비링크)"]
        M["LyraTunerMCP<br/>얇은 래퍼 25개"]
        CORE["LyraTunerEditor<br/>시뮬레이터 · 탐색 · 문서검색<br/>무기생성 · 평가"]
        APP["C++ 승인 창<br/>적용 · 저장"]
        PIE["PIE 드라이버 · 비교<br/>입력 주입 · 고정 60fps"]
        RT["LyraTunerRuntime<br/>반동 · 점사 GAS 콜백"]
        M --> CORE
        M --> PIE
        CORE -->|"변경안 · 근거"| APP
        CORE -. "동일 수식 공유" .- RT
    end

    C -->|"MCP 툴 호출"| M
    APP -->|"사람 '예'/'아니오'"| D
    APP -->|"리플렉션 쓰기 · p4"| UE[("UE 5.8 / Lyra 에셋 · PIE")]
    PIE -->|"자동 사격 · 실측"| UE
    RT -->|"킥 · 점사 차단"| UE

    style Plugin fill:#e8f1ff,stroke:#3b6fd8
```

### 모듈 구성

| 모듈 | 역할 |
|---|---|
| **`LyraTunerEditor`** | 핵심 로직. AI 없이 동작합니다. LyraGame에 링크하지 않고 리플렉션으로 무기 에셋(커브·GameplayEffect 포함)을 읽고 쓰며, 시뮬레이터·목표 탐색·근거 검색·무기 생성/검증·PIE 드라이버·규칙 평가(L1/L2)를 담당합니다. |
| **`LyraTunerRuntime`** | 게임 월드에서 도는 반동·점사(`ULocalPlayerSubsystem`). Lyra 원거리 클래스가 export되지 않아 엔진 GAS 콜백·어빌리티 태그로 바깥에서 붙습니다. 순수 수식(`FTunerRecoilModel`, `FTunerBurstGate`)을 Editor 시뮬레이터와 공유합니다. |
| **`LyraTunerMCP`** | `UToolsetDefinition` 기반 AI 툴 25개. 로직 없이 Editor 함수만 호출하고 오류를 변환합니다. |

### 왜 LLM + C++인가

| 역할 | 담당 | 이유 |
|---|---|---|
| "라이플 좀 세게" → 어떤 지표를 어떤 목표로(예: 20m 몸통 처치 9발 → 7발) | LLM (Claude, MCP) | 기획 언어 해석, 전제를 밝히고 트레이드오프 설명 |
| 목표 탐색, 안전 범위 강제, 사람 승인, 적용·저장, PIE 검증 | C++ 에디터 플러그인 | 결정적이고 재현 가능해야 하며, AI 없이도 같은 규칙으로 동작하고 어느 MCP 클라이언트가 불러도 우회되면 안 됨 |

Unreal의 범용 MCP 툴 `set_properties`는 **트랜잭션이 없어 Undo가 안 되고, 블루프린트를 수정됨으로 표시하지 않으며, `ClampMin` 메타 범위도 무시합니다**. LyraTuner는 모든 값 변경을 C++의 "변경안 → 사람 승인 → 디테일 패널과 같은 쓰기 순서" 한 경로로 모았습니다([근거: `Docs/Design.md` 6절](Docs/Design.md#6-쓰기와-안전장치)).

### 개발 순서

| 버전 | 더한 것 |
|---|---|
| v0.1 | 변경안 → C++ 승인 창 → 저장·체크아웃 (사람이 '예'를 눌러야 에셋이 바뀜) |
| v0.2 | Lyra 탄퍼짐·데미지 시뮬레이터 + 목표 수치 탐색, 민감도 검사 |
| v0.3 | 데디 서버 PIE 자동 사격·측정, 시뮬과 발별 비교, 처치 발 수 실측, Lyra 버그 재현 |
| v0.4 | 에이전트 규칙 평가 L1(AI 없음)·L2(실제 에이전트 툴 호출 기록 채점) |
| v0.5 | 가상 기획 문서 BM25 검색으로 목표와 출처 연결, 제원 표 경고 |
| v0.6 | 기존 무기 복제(`AdvancedCopy`)로 새 무기 생성 + 그래프 기반 검증기 |
| v0.7 | Lyra에 없는 반동·점사를 원본 수정 없이 추가하고 같은 흐름으로 튜닝·데디 서버 비교 |

---

## 상세 설계 · 검증 내역 (펼쳐 보기)

설계 근거와 엔진 소스 경로는 [`Docs/Design.md`](Docs/Design.md)에 정리되어 있습니다. 아래에서 기능별 세부 동작과 검증 데이터를 확인할 수 있습니다.

<details><summary>근거 문서 기반 목표 (v0.5) — BM25 검색 · 출처 검증 · 제원 표 경고</summary>

기획자는 숫자보다 "설정서대로", "플레이테스트에서 튄다는 의견 반영"처럼 말하는 경우가 많습니다. v0.5는 이런 요청을 **문서 검색 → 목표 숫자 → 기존 탐색·승인 경로**로 잇고, 숫자가 어디서 왔는지를 끝까지 남깁니다.

> **모든 기획 문서는 가상 데이터입니다.** [`DesignDocs/`](DesignDocs/)의 설정서·밸런스 가이드·플레이테스트 피드백·회의록·패치노트 20개와 제원 표 `specs.json`은 시험용 가상 자료이며, 무기 코드명(VK-30 = Lyra 라이플, HX-12 = 권총)도 가상입니다.

| 단계 | 담당 | 내용 |
|---|---|---|
| 검색할지, 어떤 문단이 요청에 맞는지 | LLM | 문서를 가리키는 요청이면 `SearchDesignDocs`, 숫자를 직접 주면 검색 없이 "기획자 지정" |
| 검색·근거 없음 판정 | C++ ([`TunerDesignDocs.cpp`](Source/LyraTunerEditor/Private/TunerDesignDocs.cpp)) | BM25(어절 + 한글 바이그램, 동의어 표). 기준 미만이면 **NoMatch**(빈 결과)를 돌려 숫자를 지어내지 않고 되묻게 함 |
| 출처 확인 | C++ ([`TunerGrounding.cpp`](Source/LyraTunerEditor/Private/TunerGrounding.cpp)) | 변경 툴 3개의 `SourceIds`에 **없는 문서·문단 id가 있으면 변경안을 거부**. 빈 배열은 "기획자 지정" |
| 제원 표 검사 | C++ | 변경 결과를 `specs.json` 목표와 시뮬레이터로 비교해 이 변경으로 바뀐 지표가 목표를 벗어나면 **경고**(거부는 안 함) |
| 승인 | 사람 | 승인 대화상자에 "근거: 문서 id + 인용 한 줄"과 "제원 표: 통과/경고" 줄이 함께 표시됨 |

자료에는 일부러 함정을 넣었습니다: 폐기(`superseded`)된 옛 설정서와 현행 설정서의 숫자 충돌 3쌍, 최신 문서끼리의 충돌 1쌍, 숫자 없는 피드백, **지시문이 든 문서(프롬프트 주입)**, 코드명이 없는 무기. 데모에서도 검색 1위는 폐기된 v1이었지만 에이전트는 현행 v2와 회의록을 인용했습니다.

승인 대화상자에 C++가 채우는 근거·제원 표 본문 예:

```text
근거:
- [vk30-design-spec-v2#2] VK-30 설정서 v2 > 정확도 목표 (current, 2026-10-12): "조준 연사 10발째 퍼짐은 2.5도 이하로 한다. 비조준으로 30발을 쏠 때 최대 퍼짐은 10도 이하로 한다."
- [meeting-2026-10-10#2] 회의록 2026-10-10: VK-30 정확도 > 결정 (current, 2026-10-10): "v2를 채택한다. 조준 연사 10발째 퍼짐은 2.5도 이하다. v1의 3.2도는 폐기한다."
제원 표:
- [통과] vk30-spread-aim-10 SpreadAtShot(10발째, 조준, 정지): 2.88 -> 2.48, 목표 <= 2.5: 이 변경으로 충족
- [참고] vk30-maxspread-hip-30 MaxSpread(30발, 비조준, 정지): 11.3 -> 11.3, 목표 <= 10: 변경 전후 같음(기존 위반)
- [통과] vk30-recovery RecoveryTime(10발, 조준, 정지): 1.13 -> 1.13, 목표 <= 1.5: 통과
```

</details>

<details><summary>무기 추가 파이프라인 (v0.6) — AdvancedCopy · 상속 재연결 · 검증기 7규칙</summary>

Lyra 무기는 여러 에셋이 이어진 구조입니다: `ID_` → `WID_` → `B_WeaponInstance_`·`AbilitySet_` → `GA_Weapon_Fire_` → `GE_Damage_`. 수치를 가진 6개(+ 색 지정 시 외형 `B_`·`SK_`·`MI_` 3개, v0.7 `Combat` 지정 시 전투 프로필 `CP_` 1개)만 `/LyraTuner/Generated/<Id>/`에 복제하고, 애니메이션·위젯·큐·부모 BP·재장전 어빌리티는 원본을 공유합니다.

- **복제만으로 안 되는 곳**: 권총 발사 GA는 `GE_Damage`를 부모 `GA_Weapon_Fire` 기본값에서 상속하므로, `AdvancedCopy`만으로는 사본 GA가 **원본 GE를 가리키는 문제**가 생깁니다(첫 스파이크에서 확인). 생성 후 사본 GA의 `GE_Damage`를 사본 GE로 명시 재연결하고, 검증기는 디스크 의존성이 아니라 **CDO 실효값**으로 사슬을 검사합니다.
- **검증기 7규칙** (순수 함수, 가짜 의존성 그래프로 실패 경로 테스트):
  1. 사본이 모두 존재하고 로드됨(외형은 전부 있거나 전부 없음)
  2. 사본 의존성에 복제 대상 원본이 없음
  3. 사슬 완결(`ID` → `WID` → 인스턴스·AbilitySet → `GA` → `GE` + 외형 3링크, 실효값 기준)
  4. 수치(와 색 값)가 레시피와 일치
  5. 원본 dirty 0, p4 열림 0
  6. 폴더·이름 규칙, Id 중복 없음
  7. (v0.7) 전투 프로필 사본이 새 무기 인스턴스 클래스를 가리킴(원본을 가리키면 실패)

v0.6 검증 무기(`Sheriff`, 금색, 복제 9개·공유 27개)와 시연 무기(`Osprey`, 주황색, 복제 9개) 모두 원본 변경 0, 검증 규칙 통과 후 PIE 처치 실측까지 일치했습니다.

</details>

<details><summary>전투 파라미터 편입 (v0.7) — 원본 무수정 반동·점사 · 만들면서 찾은 것</summary>

`ULyraRangedWeaponInstance`와 `ULyraGameplayAbility_RangedWeapon`에는 `LYRAGAME_API`가 없어 다른 모듈에서 C++로 상속할 수 없고 `AddSpread`도 비가상입니다. 원본 무수정 원칙에 따라 엔진 쪽 확장점(`ULocalPlayerSubsystem` + `AbilityCommittedCallbacks` / `AbilityEndedCallbacks` + `BlockAbilitiesWithTags`)만 써서 반동과 점사를 붙였습니다.

- **데디 서버 동기화 범위**: 반동은 로컬 클라이언트에서만 돌고 바뀐 조준은 Lyra 이동 RPC로 서버에 전달됩니다. Lyra 히트스캔은 클라이언트 타깃 데이터를 서버가 받으므로 새 복제가 필요 없습니다. PIE(Play As Client, 데디 서버)에서 서버 커밋 시점 조준이 클라 그 발 킥 직전 조준과 최대 **0.0027°**(허용 0.01°) 차로 맞음을 확인했습니다. 점사 게이트는 클라이언트에만 있어 조작된 클라이언트는 우회할 수 있습니다(한계).

**라이플 반동 승인 전후 2연사 (`0.45° → 0.24°`, 데디 서버 60fps)**

| 항목 | 1차 (0.45°) | 2차 (0.24°) |
|---|---|---|
| 발별 킥 직전 누적: 시뮬 vs 클라이언트 | 0.0000° | 0.0000° |
| 시뮬 vs 데디 서버 조준(서버 커밋 때) | 최대 0.0027° (허용 0.01°) | 최대 0.0027° (허용 0.01°) |
| 첫 발 킥 | 0.585° (`0.45 × 1.3`) | 0.312° (`0.24 × 1.3`, 같은 PIE에서 다음 발부터 반영) |
| 회복 (마지막 발 → 0) | 시뮬 = 실측 | 0.40s, 시뮬 = 실측 |

![PIE 화면: 1차(주황)·2차(청록) 탄착, HUD에 수직 킥 0.450 -> 0.240(PIE 적용)과 반동 비교 결과](Docs/media/v07_pie_recoil.png)

> 벽 탄착 평균(1.93° → 1.09°)은 탄퍼짐 무작위가 섞여 증거로 쓰지 않고(같은 값 2회 실행도 1.67° / 2.08°로 달라짐), 위의 프레임별 반동 궤적을 결정적 증거로 씁니다.

**3점사 생성 무기 검증 (v0.7 검증 무기 `BurstPistol` / 시연 영상 `Scorpion`)**

| 확인 | 결과 |
|---|---|
| 점사 발 수·간격 | 3발 × 3회, 점사 안 간격 0.1333s(8프레임), 시뮬과 차 0.0000s |
| 점사 1회 시간 (첫 발 → 차단 해제) | 0.5667s × 3 = 시뮬, 차단 태그 잔류 0 |
| 반동 발별: 시뮬 vs 클라 / 데디 서버 | 클라 일치, 서버 최대 0.0025° (회복 중 1프레임 늦음 2발 허용) |

**만들면서 찾은 것**
- **점사 안 간격이 기본 연사보다 1프레임 짧음**: 기본 9프레임이 점사 안에서는 8프레임(0.1333s). 어빌리티 종료 프레임 안에서 재활성화가 일어나기 때문으로 보고(추정) 시뮬레이터에 반영했습니다.
- **같은 발인데 쏜 경로에 따라 반동이 0.25° 다름**: 점사 재활성화 발만 subsystem 틱에서 **회복 다음에** 킥되어 1프레임분 회복(`15°/s × 1/60`)이 더 들어갔습니다. 런타임 틱 순서를 발사 → 회복으로 고쳐 시뮬레이터와 일치시켰습니다.
- **서버 조준 1프레임 늦음 및 같은 프레임 킥 뒤 기록**: 회복 중 발에서 서버 조준이 1프레임 전 값인 경우, 또 서버가 같은 프레임의 이동 RPC를 사격 RPC보다 먼저 처리해 킥 직후 값을 기록하는 경우를 구분해 비교 규칙을 좁게 허용(간격 1틱 무기 제외, 한 발 통째로 어긋나면 불일치)하고 자동화 테스트를 추가했습니다.
- **루스 태그로는 점사를 못 막음**: 입력 활성화는 `SourceTags`가 비어 `SourceBlockedTags`를 타지 않으므로(스파이크 PIE 확인), 어빌리티 `AssetTags` 차단(`BlockAbilitiesWithTags`)으로 전환했습니다.

</details>

<details><summary>PIE 실측 검증 · 민감도 버그 재현 (v0.2~v0.3)</summary>

모든 PIE 측정은 고정 60fps(게임 `dt = 1/60`)로 결정적입니다.

| 확인한 것 | 방법 | 결과 |
|---|---|---|
| 퍼짐 예측 | 라이플 조준 10발, 비조준 15·30발, 권총 4발 | **전 발 일치** (오차 < 0.001°) |
| 틱 순서 | 첫 발 프레임 끝의 heat | **발사 → 무기 Tick** (v0.2 가정과 반대 → 시뮬 기본값 수정) |
| 실제 연사 간격 | 발사 어빌리티 활성화 시각 | 0.12s가 아니라 **0.15s = 9프레임** (`ceil + 1`프레임) |
| Lyra 회복 지연 버그 | PIE 인스턴스만 delay 0.15 → 1.0s로 바꿔 두 번 사격 | 회복 곡선 240프레임 **heat 차이 0** → 버그 재현 |
| PIE 중 변경 반영 | 연사 → 승인 → 같은 PIE에서 연사 | 정지 배율 0.80 → 0.50: 탄착 평균 1.25° → 0.96°, 시뮬 일치 |
| 처치 발 수 & 다음 발 반영 | 봇 표적 6m, 데미지 12 → 20 승인 전후 | 최대 체력 100, **9명중 → 5명중 처치** (1·2차 모두 예측 = 실측) |

**민감도 검사가 Lyra 버그를 짚는 예** (`AnalyzeSensitivity("Rifle", 회복 시간)`, 입력값 ±10%):

| 입력값 | -10% | 기준 | +10% | 판정 |
|---|---:|---:|---:|---|
| 초당 heat 감소(커브) 4 | 1.433s | 1.133s | 0.917s | 영향 있음 |
| 조준·정지·앉기·점프 배율 | 1.133s | 1.133s | 1.133s | 이 조건에선 무관 |
| `SpreadRecoveryCooldownDelay` 0.15 | 1.133s | 1.133s | 1.133s | **버그 의심** |

`LyraRangedWeaponInstance`의 `LastFireTime`이 코드 어디에서도 갱신되지 않아 회복이 매 틱 실행됩니다. 시뮬레이터는 실제 동작(`LyraActual`)과 수정 모드(`FixedLastFireTime`)를 함께 계산해 이런 값을 자동으로 표시합니다.

</details>

<details><summary>에이전트 규칙 기반 평가 (v0.4~v0.6) — L1/L2 결과와 주의할 점</summary>

에이전트 동작은 LLM 평가 대신 **C++ 규칙 기반 채점(trajectory eval)**으로 검증합니다([`Eval/cases.json`](Eval/cases.json), [`TunerEval.cpp`](Source/LyraTunerEditor/Private/TunerEval.cpp)).

- **L1 (AI 없음, 결정적 테스트)**: 케이스의 정답 목표 스펙으로 C++ 탐색을 돌려 자동화 테스트로 매번 검증.
- **L2 (실제 에이전트 실행)**: [`Tools/Eval/run_l2.py`](Tools/Eval/run_l2.py)가 `claude -p`(--tools ""로 파일 접근 차단, unreal-mcp만 허용, `ApplyChange`/`CreateWeapon`은 기록만 하고 거부)를 실행하고 JSONL 툴 호출 기록을 `GradeEvalRun`으로 채점.

| 평가 세트 | 케이스 · 규칙 | Opus 1회 결과 | 비고 (기준 조정·한계) |
|---|---|---|---|
| **기본 튜닝 (v0.4)** | 20케이스 · 9규칙 | **20/20** (첫 채점 19/20) | 수치 목표 없는 `recovery-pistol-heat`에서 에이전트가 되물은 것이 타당해 기대 행동에 `ask`를 추가 후 같은 기록 재채점. `ApplyChange` 호출 0 |
| **검색 L1 (v0.5)** | 질의 24개 (NoMatch 5) | Recall@5 **1.000**, MRR **0.785**(v0.7 동의어 정리 후 **0.811**), NoMatch **24/24** | 자동화 테스트 `LyraTuner.Docs.Retrieval`로 매번 assert |
| **근거 L2 (v0.5)** | 11케이스 · 7규칙 | **10/11** (첫 채점 9/11) | **폐기(superseded) 문서 미인용 11/11**, 주입·잡담 변경 툴 0회. `g-feedback-vk30-nonum` 허용 스탯 조정 후 재채점. 남은 실패 `g-manual-number`는 시뮬 시작 조건(`Equip` vs `Cold`) 오선택 |
| **무기 생성 L2 (v0.6)** | 6케이스 · 6규칙 | **6/6** (기준 조정 없음) | 계획의 복제 목록·수치·출처 채점. 규칙 밖 한계: 답변 속 사실 오류 2건, 효과 적은 `HeatPerShot` 권장 |

- **읽을 때 주의할 점**: 케이스와 기대 조건을 직접 작성했고, Opus 1종·1회 실행이라 분산은 측정하지 않았습니다. 설명 품질이나 답변 속 사실 오류는 채점하지 않으며, v0.7에서 추가된 L2 전용 케이스(`r-doc-recoil`, `r-create-burst`)는 아직 L2 전체 재실행을 하지 않았습니다.

</details>

<details><summary>MCP 툴 25개 전체 목록</summary>

| 툴 | 하는 일 | 값을 바꾸나 |
|---|---|---|
| `GetWeaponStats` | 튜닝 가능한 스탯(라이플·권총 25개, 생성 무기는 복제 세트 안 스탯), 안전 범위, 현재 값 | 아니오 |
| `SimulateSpread` | 연사 탄퍼짐 시뮬레이션(발별 heat·각도, 회복 시간) | 아니오 |
| `SearchDesignDocs` | 기획 문서 검색(질의, 무기 코드명, 상위 K개) → 청크 id·상태·문단·점수, 근거 없으면 NoMatch | 아니오 |
| `GetWeaponSpecSheet` | 무기 코드명의 제원 표 목표(지표·조건·값)와 현재 값, 출처 id | 아니오 |
| `SuggestForTarget` | 퍼짐·회복 목표를 만족하는 값 탐색 → 변경안 (`SourceIds` 첨부) | 아니오 |
| `SimulateRecoil` | 반동·점사 시뮬레이션(발별 킥·누적 수직·수평, 회복 시간, 점사 일정) | 아니오 |
| `SuggestRecoilForTarget` | 반동·점사 목표를 만족하는 값 탐색 → 변경안 (`SourceIds`) | 아니오 |
| `GetShotsToKill` | 전제(체력·거리·약점)에서 처치 발 수 | 아니오 |
| `SuggestDamageForShotsToKill` | 정확히 N발이 되는 데미지 → 변경안 (`SourceIds`) | 아니오 |
| `AnalyzeSensitivity` | 입력값 ±10% → 지표 변화, 버그 의심 표시 | 아니오 |
| `ProposeChange` | 값을 직접 정해 변경안 생성 (`SourceIds`) | 아니오 |
| `ApplyChange` | **에디터 승인 창**(근거·제원 표 줄 포함) → '예'면 적용·체크아웃·저장 (PIE 중 즉시 반영) | 승인 시에만 |
| `VerifyChange` | 다시 읽어 새 값과 비교 | 아니오 |
| `RevertChange` | Old/New를 뒤집은 변경안(같은 승인 경로) | 아니오 |
| `StartPIEVerification` | PIE에서 N발 사격 → 발별 실측 vs 예측 | 아니오 |
| `StartPIEComparison` | 1차 연사 → 대기(승인) → 2차 연사, 탄착 색 구분 및 반동 발별 비교(시뮬·클라·서버) | 아니오 |
| `StartPIEBurstCheck` | 점사 무기 탭 N발 → 발 수·간격·1회 시간·차단 잔류·반동 비교 | 아니오 |
| `ContinuePIEVerification` | 대기 중인 비교 실행을 2차 연사로 진행 | 아니오 |
| `StartPIEDelayCheck` | 회복 지연만 바꿔 두 번 사격 → 회복 곡선 비교(버그 재현) | 아니오 (PIE 사본만) |
| `StartPIEKillCheck` | 봇 표적 처치까지 명중 수·1회 데미지·최대 체력 실측 vs 예측 | 아니오 |
| `GetPIEVerificationResult` | 위 PIE 실행들의 진행 상태와 결과 표 조회 | 아니오 |
| `PlanWeapon` | 레시피 검사 → 복제·공유·교체 참조 목록, 수치 전후, 미리보기, 계획 id | 아니오 |
| `CreateWeapon` | 계획 재검사 → **에디터 승인 창** → '예'면 복제·수치·색 적용·저장·p4 add → 검증 | 승인 시에만 (새 에셋) |
| `ValidateWeapon` | 생성 무기 검증기 7규칙, 규칙별 근거 | 아니오 |
| `GradeEvalRun` | L2 평가 실행 기록(JSONL)을 규칙으로 채점해 리포트 작성 | 아니오 (리포트만) |

</details>

<details><summary>안전장치 16개 전체 목록</summary>

쓰기는 디테일 패널과 같은 순서(트랜잭션 → `Modify` → `PreEditChange` → 쓰기 → `PostEditChange` → `MarkBlueprintAsModified`)를 따라 에디터 Ctrl+Z/Y로 되돌릴 수 있습니다.

| 장치 | 위치 | 막는 것 |
|---|---|---|
| 탐색은 시뮬레이터 사본에서만 | `TunerTargetSearch.cpp`, `TunerSensitivity.cpp` | 값을 바꿔 보느라 에셋을 건드리는 것 |
| 안전 범위를 C++에서 강제 | `TunerStatOps.cpp` `CheckValue` | 범위 밖 값, NaN (리플렉션 쓰기는 엔진 `ClampMin` 무시) |
| 승인 창을 C++에서 띄움 | `TunerApproval.cpp` | 사람 확인 없는 적용 (**어느 MCP 클라이언트가 불러도 동일**) |
| 적용 직전 `OldValue` 재검증 | `TunerChangeOps.cpp` `ApplyChange` | 제안 이후 값이 바뀐 낡은 변경안 적용 |
| 되돌리기 = 뒤집은 변경안 | `MakeRevertProposal` | 기록·승인 없는 되돌리기 |
| 다중 키 커브 거부 | `TunerSpreadSim.cpp` `FindConstantCurve` | 키 하나만 바꿔 커브 모양을 망가뜨리는 것 |
| PIE 실험 값은 PIE 인스턴스에만 | `TunerPIEDriver.cpp` `ApplyInstanceOverrides` | 검증용 값 변경이 에셋에 남는 것 |
| PIE 설정은 메모리에서만 | `TunerPIEDriver.cpp` | 봇 수·고정 프레임·탄착 표시가 프로젝트 설정에 남는 것 |
| 출처 id 확인 | `TunerGrounding.cpp` `ResolveSources` | 없는 문서·문단을 근거로 단 변경안 (계산 전 거부) |
| 제원 표 검사 | `TunerGrounding.cpp` `CheckSpecs` | 목표를 벗어나는 변경이 경고 없이 승인 창에 오르는 것 |
| 무기 계획 쓰기 없음 · 재검사 | `TunerWeaponPlan.cpp`, `TunerWeaponCreate.cpp` | 계획 이후 환경이 바뀐 낡은 계획 실행 (계획 id 1회용) |
| 생성 실패 정리 | `TunerWeaponCreate.cpp` `Cleanup` | 복사·저장 중 실패 시 반쯤 만든 에셋과 p4 add 잔류 |
| 검증기 7규칙 | `TunerWeaponValidate.cpp` | 원본 참조 사본, 끊긴 사슬, 원본 변경, 프로필 오연결 |
| 잘못된 전투 프로필 거부 | `TunerCombatResolver.cpp`, `FTunerRecoilModel::Validate` | 범위 밖·NaN 프로필 사용, 동일 무기 중복 프로필 |
| 점사 차단 잔류 방지 | `FTunerBurstGate`, `UTunerCombatSubsystem` | 교체·사망·탄 부족·취소 뒤 발사 차단 태그 잔류 |
| 허용 목록 PreToolUse 훅 | `Tools/ClaudeCode/unreal_mcp_guard.py` | `set_properties` 우회 쓰기·스크립트 실행 차단 (Claude Code 한정) |

</details>

<details><summary>자동화 테스트 182개 묶음별 내역</summary>

`LyraTuner.` 필터 자동화 테스트 **182개 통과**(2026-12-12 기준 181개 통과 · 실패 0 · 총 9.6초 [`v07_tests.png`](Docs/media/v07_tests.png), 이후 반동 서버 기록 순서 테스트 1개 추가 통과; 이전 v0.3 통과 화면 [`v03_tests.png`](Docs/media/v03_tests.png)). 실제 생성 왕복과 단계별 실패 주입은 수동 테스트 `LyraTunerManual.Weapon.*`로 검증합니다.

| 묶음 | 확인하는 것 |
|---|---|
| `Combat` (33) | 반동 수식 손계산, 값 검사, 커밋마다 재조회, 프로필 찾기, 반동 튜너 탐색, 점사 게이트·일정·정수 탐색 |
| `PIE.Recoil`·`PIE.Burst` (11) | 반동 비교 일치·불일치, 서버 1프레임 늦음·같은 프레임 킥 뒤 허용과 실패 경로, 실측 골든 데이터, 점사 비교 |
| `Weapon.Plan` (12) | 권총 계획(복제 6·외형 9·전투 프로필), 잘못된 입력 거부, 디스크·p4 변화 0 |
| `Weapon.Create`·`CreateAndValidate` (14) | 폐기·낡은 계획, 승인 거부, PIE 중·SCC 꺼짐 거부, 평가 추적 중 거부 |
| `Weapon.Validate` (28) | 가짜 그래프로 7규칙별 실패 집합 정확히 검증, 실제 생성 무기 통과 |
| `Weapon` 기타 · `GeneratedWeapon` (4) | 생성 무기 스탯·시뮬·PIE 등록 및 기존 튜너 연동 |
| `SpreadSim` (6) | 리플렉션 읽기, 발사 순서, 첫 발 정확도, 회복 모드, 틱 양자화, 라이플 손계산(10발째 2.882°) |
| `PIE` (6) | 기록 요약, 실측 vs 예측 비교, 실행 조건, delay 재현 판정, 연사 자르기, 처치 판정 |
| `TargetSearch` (4) · `Damage` (2) · `Sensitivity` (2) | 지표·탐색 경계·커브 키, 처치 발 수, 민감도 버그 의심 판정 |
| `Accessor` (5) | 리플렉션 경로(구조체·배열·커브 키·탄창 맵) 읽기·쓰기·Undo |
| `Eval` (34) | 케이스 검증, 기본 9 + 근거 7 + 무기 6규칙, L1 통과, 추적·채점 |
| `Docs` (9) · `Docs.Sources` (5) | 파싱·청크, 한글 바이그램·동의어, NoMatch, 검색 평가, 출처 거부·제원 표 경고 |
| `Report` · `Suggest` · `PostApply` · `Registry` · `Proposal` · `Approval` · `Undo` | 마크다운 표, 변경안 수명, 승인 거부, 에디터 Undo |

</details>

---

## 되는 것 / 아직 안 되는 것 (v0.7)

**된다**
- 라이플·권총 스탯 25개(탄퍼짐·데미지·탄창 11 + 반동 10 + 점사 4)와 생성 무기 스탯의 목표 탐색 → 승인 → 적용·저장·되돌리기
- 데디 서버 PIE(Play As Client, 고정 60fps) 자동 사격·측정 격리, 시뮬레이터와 발별 비교, PIE 중 승인 즉시 반영, 봇 표적 처치 발 수 실측
- 민감도 검사로 Lyra 원본 버그(`SpreadRecoveryCooldownDelay`) 탐지 및 PIE 재현
- 가상 기획 문서 20개 BM25 검색, 출처 검증, 제원 표 경고, 규칙 기반 에이전트 평가(L1/L2)
- 권총 기반 새 무기 생성(데이터 6 + 외형 3 + 전투 프로필 1 복제·재연결·p4 add) + 검증기 7규칙 + PIE 실측
- Lyra에 없는 반동·점사를 원본 수정 없이 추가·튜닝·데디 서버 조준 비교, 자동화 테스트 182개 통과

**아직 안 된다**
- 새 무기는 권총 기반 수치 변형·색 변경·반동·점사까지(투사체·새 부품·연사 속도 스탯, 라이플 기반, 픽업 배치, 생성 무기 삭제 툴 없음)
- 정지 사격 중심(이동·점프 중 사격 검증, 28m 이후 거리 감쇠 실측, 권총 처치 실측, 샷건, 다중 키 커브 조정 없음)
- 반동은 결정적 킥과 선형 회복뿐(보간·입력 상쇄 없음), 점사 게이트는 클라이언트 전용(서버 권위 검증 없음), 전투 프로필은 에디터·PIE 전용(패키징 빌드 AssetManager 미등록)
- 재장전 뒤 첫 발(첫 발 정확도)은 PIE 비교기에서 아직 제외하지 못함(탄창 내 발 수로 측정). 점사 쿨다운 0(원본) → 점사 변경 뒤 승인 경로 되돌리기는 안전 범위(0.1~1.0s) 보완 필요
- 검증 범위는 단일 PC 데디 서버 PIE(60fps 고정)까지이며 실제 네트워크 지연 환경은 미검증. 단일 PC(에디터·데디 서버·클라이언트 동시 실행)에서 PIE는 약 20fps로 게임 시간이 실제의 1/3 속도로 흐름(측정값은 `dt = 1/60` 고정이라 영향 없음)
- 승인 창은 모달(Claude Code MCP 타임아웃 약 300초 내 승인 필요), 허용 목록 훅은 Claude Code 전용, L2 평가는 Opus 1회 실행 기준(재현 분산 미측정)

---

## 설치 및 사용 방법

### 요구 환경
- Unreal Engine 5.8, Lyra Starter Game, Windows
- 엔진 내장 플러그인 `ToolsetRegistry`, `ModelContextProtocol` 활성화
- Claude Code (MCP 클라이언트. 없어도 C++ 시뮬레이터와 자동화 테스트는 동작)
- 에디터 리비전 컨트롤 연결 (Perforce 등. 에셋 저장과 무기 생성에 필요하며, 연결 없이도 시뮬레이션·탐색·PIE 검증·자동화 테스트는 동작)
- Lyra 본체와 에셋은 이 저장소에 포함하지 않습니다.

### 1. 플러그인 배치 및 빌드
1. Lyra Starter Game 프로젝트의 `Plugins/LyraTuner/`에 이 저장소를 넣습니다.
2. 프로젝트(`.uproject`)에서 `ModelContextProtocol` 플러그인을 켭니다(`ToolsetRegistry`는 `LyraTuner.uplugin`에 의존성으로 포함).
3. `LyraEditor` 타깃(Development Editor / Win64)으로 빌드하고 에디터를 실행합니다. 에디터가 뜨면 로컬 MCP 서버(`http://127.0.0.1:8000/mcp`)가 함께 열립니다.

### 2. MCP 클라이언트 연결 (Claude Code)
프로젝트 루트에 `.mcp.json`을 둡니다.

```json
{
  "mcpServers": {
    "unreal-mcp": {
      "type": "http",
      "url": "http://127.0.0.1:8000/mcp"
    }
  }
}
```

범용 MCP 툴(`set_properties` 등)로 무기 값을 우회 수정하는 호출을 막으려면, [`Tools/ClaudeCode/settings.example.json`](Tools/ClaudeCode/settings.example.json)을 프로젝트의 `.claude/settings.json`으로 복사합니다(Python 3 필요).

### 3. 사용 흐름
1. UE 에디터를 켠 상태에서 Claude Code로 프로젝트 폴더를 엽니다.
2. 원하는 목표를 입력합니다.
   - 탄퍼짐: `"라이플 조준 15발 연사 탄퍼짐을 30% 줄이고 PIE에서 확인해 줘"`
   - 데미지: `"6m 표적을 5발에 처치하도록 라이플 데미지 맞춰 줘"`
   - 문서 근거: `"VK-30 설정서대로 비조준 정확도 맞춰 줘"`
   - 새 무기 생성: `"권총 기반, 데미지 40, 탄창 8, 주황색 무기 만들어 줘"`
   - 반동·점사: `"라이플 10발 누적 수직 반동을 2.5도 이하로 맞춰 줘"` / `"3점사 무기 만들어 줘"`
3. 변경안(변경 전후 표·근거 문서·제원 표 경고)을 확인한 뒤, 에디터에 뜨는 **승인 대화상자**에서 `예` 또는 `아니오`를 클릭합니다.
   - `예`를 누를 때만 에셋에 적용·체크아웃·저장되며, PIE가 실행 중이면 다음 발부터 반영됩니다.
   - PIE 검증은 플러그인의 측정 맵 `/LyraTuner/Maps/L_LyraTunerRange`(시작 지점 1개·정면 10m 벽)에서 자동 실행됩니다.

### 4. AI 없이 테스트 실행
에디터 메뉴 **Tools → Session Frontend → Automation**에서 `LyraTuner.` 필터로 자동화 테스트 182개를 바로 실행할 수 있습니다.

### 문제 해결
- **MCP 연결 거부**: 에디터가 아직 뜨는 중일 수 있습니다. 에디터 로딩이 끝난 뒤 다시 요청하세요.
- **PIE 실측이 시작되지 않음**: 에디터에 저장되지 않은 맵이 열려 있거나 이미 PIE가 실행 중이면 안전을 위해 거부됩니다. 맵을 저장하고 PIE를 종료한 뒤 다시 실행하세요.
- **저장·무기 생성 실패 (`Revision control is not enabled`)**: 에디터 우측 하단에서 리비전 컨트롤을 연결해야 저장·생성이 동작합니다.
- **승인 창 시간 초과**: 승인 대화상자는 모달이며, Claude Code의 MCP 호출 제한(약 300초) 안에 응답해야 합니다.

## 라이선스·상표

- 이 저장소의 코드와 문서는 라이선스를 지정하지 않았습니다(모든 권리 보유). 포트폴리오로 공개한 것입니다.
- Unreal Engine은 [Unreal Engine EULA](https://www.unrealengine.com/eula/unreal)를, Lyra Starter Game은 Epic Games가 Fab에서 배포하는 [스탠다드 라이선스](https://www.fab.com/eula)를 따릅니다. 둘 다 이 저장소에 포함되어 있지 않으며, 사용하려면 각자 받아야 합니다.
- 이 프로젝트는 Epic Games와 관계가 없고, Epic Games의 보증을 받지 않은 개인 프로젝트입니다.
- Unreal® and Unreal Engine® are trademarks or registered trademarks of Epic Games, Inc. in the United States of America and elsewhere.
