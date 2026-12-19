# LyraTuner 설계 근거 (v0.7)

LyraTuner의 시뮬레이터·접근기·안전장치·PIE 검증이 **어떤 엔진·Lyra 코드에 근거하는지** 정리한 문서입니다. 경로는 Unreal Engine 5.8 / Lyra Starter Game 기준입니다. `(PIE 확인)`은 실제 게임에서 측정해 맞은 것, `(추정)`은 코드로만 확인한 것입니다.

## 1. 원칙

- **탐색은 시뮬레이터에서만.** 값을 바꿔 보는 일은 에셋에서 읽은 사본으로만 하고, 에셋에는 사람이 승인한 최종값 하나만 씁니다.
- **실제 동작을 따른다.** 시뮬레이터는 현재 실제 실행되는 Lyra 동작을 그대로 구현합니다. 엔진 버그도 기본 모드에 포함하고, 수정 시 동작은 별도 비교 모드로 둡니다.
- **Lyra 원본은 수정하지 않는다.** LyraGame 모듈에 링크하지 않고 리플렉션으로 읽고 씁니다(`ULyraRangedWeaponInstance`는 export되지 않음, `LyraRangedWeaponInstance.h:20`).

## 2. 탄퍼짐 시뮬레이터

Lyra의 탄퍼짐은 무기 인스턴스의 `heat` 값 하나로 움직입니다.

| 단계 | Lyra 동작 | 근거 |
|---|---|---|
| 발사 | 현재 각도 × 배율로 **먼저 쏘고**, 그 다음 `AddSpread()` | `LyraGameplayAbility_RangedWeapon.cpp:391-393`(트레이스), `:531-536`(AddSpread) |
| heat 증가 | `heat += HeatToHeatPerShot(heat)`, `spread = HeatToSpread(heat)` | `LyraRangedWeaponInstance.cpp:111-123` |
| heat 범위 | 세 커브 time 범위의 합집합으로 클램프 | `ComputeHeatRange`, `:88-103` |
| 회복 | `TimeSince(LastFireTime) > SpreadRecoveryCooldownDelay`이면 `heat -= CoolDown(heat) × dt` | `:148-157` |
| 최종 각도 | `CurrentSpreadAngle × (조준 × 정지 × 앉기 × 점프)` | `UpdateMultipliers`, `:166-217` |
| 첫 발 정확도 | 허용 && 퍼짐 최소 && 배율 최소(조준 배율 도달 포함)이면 배율 0 | `:81`, `:163`, `:166-216`, `.h:48` |
| 장착 직후 | heat = 범위 중간 | `OnEquipped`, `:53-56` |

### 실제 동작에 있는 버그: 회복 지연이 무효

`LastFireTime`(`LyraRangedWeaponInstance.h:194`, 초기값 0)은 코드 어디에서도 대입되지 않습니다. 발사 시 갱신되는 것은 부모 클래스의 `TimeLastFired`뿐입니다(`LyraWeaponInstance.cpp:54-59`). 그래서 월드 시간이 `SpreadRecoveryCooldownDelay`를 넘은 뒤에는 **회복이 매 틱 실행**되고, 회복 지연 값은 아무 영향이 없습니다.

시뮬레이터의 기본 모드(`LyraActual`)는 이 동작을 그대로 따르고, 비교용 `FixedLastFireTime` 모드는 "마지막 발 이후 delay가 지나야 회복"합니다. 민감도 검사는 두 모드를 함께 계산해서 **실제로는 영향이 0인데 수정 모드에서는 영향이 있는 값**을 "버그 의심"으로 표시합니다.

### 발사 간격

발사 어빌리티(`GA_Weapon_Fire`)의 `FireDelayTimeSecs`는 어빌리티 한 번의 지속 시간입니다(타이머 → `EndAbility`). `ActivationPolicy = WhileInputActive`이고 쿨다운이 없어서, 입력을 누르고 있으면 어빌리티가 끝날 때마다 다시 활성화됩니다. 라이플·권총은 0.12s입니다.

실제 간격은 **(ceil(0.12 / dt) + 1)틱**입니다. 타이머가 만료된 프레임에 어빌리티가 끝나고, 다음 프레임 입력 처리에서 다시 활성화되기 때문입니다. 60fps에서 8 + 1 = 9틱 = **0.15s**(PIE 확인). v0.2는 8틱(0.133s)으로 가정했었습니다.

권총은 같은 정책이지만 누르고 있어도 1발만 나갑니다(PIE 확인, 그래프만 읽고 연사로 잘못 추정했던 것). 그래서 PIE 드라이버는 권총 입력을 1프레임 누름·1프레임 뗌으로 연타합니다.

### 가정 (리포트에 항상 표시)

- 배율은 자세를 충분히 유지한 정상 상태 값(`FInterpTo`·조준 카메라 블렌드 보간 미반영). PIE 드라이버는 배율이 30프레임 동안 변하지 않을 때까지 기다린 뒤 쏩니다.
- 같은 프레임에서 **발사가 무기 Tick보다 먼저**(PIE 확인). v0.2는 반대로 가정했었고, 첫 발 프레임 끝의 heat(실측 0.9333 vs 반대 순서 예측 1.0000)로 판별했습니다.
- 발사 간격 = 위의 (ceil + 1)틱(PIE 확인)

손계산 검증: 라이플 조준·정지 연사 2발째 1.678°, 10발째 2.882° (자동화 테스트 `LyraTuner.SpreadSim.RifleGolden`). 이 기본값으로 PIE 라이플 조준 10발·비조준 15·30발, 권총 4발이 모두 발별로 일치했습니다(오차 < 0.001°).

## 3. 목표 탐색

목표 스펙 = {지표, 사격 조건, 비교(≤·≥·≈), 목표값, 허용오차}. 지표는 k발째 퍼짐, 최대 퍼짐, 회복 시간(마지막 발 → 최소 퍼짐)입니다.

1. 현재 값이 이미 만족하면 "이미 충족"
2. 안전 범위를 41점 격자로 훑는다
3. 통과하는 값 중 **현재 값에 가장 가까운** 것을 고른다(가장 작은 변경)
4. 그 값과 현재 값 사이를 이분 탐색해 경계를 좁힌다
5. 0.01 단위로 통과 쪽으로 반올림한 뒤 다시 시뮬레이션해서 확인한다
6. 범위 안에서 못 찾으면 "도달 불가"와 가장 가까운 값을 참고로 돌려준다

## 4. 데미지와 처치 발 수

| 항목 | 내용 | 근거 |
|---|---|---|
| 공식 | `BaseDamage × 거리 감쇠 × 재질 배율` | `LyraDamageExecution.cpp:131` |
| 거리 감쇠 | 무기 `DistanceDamageFalloff` 커브를 거리(cm)로 평가. 라이플은 28m까지 1.0, 그 뒤 0.5 | `LyraRangedWeaponInstance.cpp:125-129` |
| 재질 배율 | `MaterialDamageMultiplier[태그]`의 곱. 라이플 `Gameplay.Zone.WeakSpot` = 1.5 | `:131-146` |
| 체력 감소 | `Health = Clamp(Health - Damage, 0, MaxHealth)`, 0 이하면 사망 | `LyraHealthSet.cpp:148` |
| 체력 기본값 | 100 (영웅 AbilitySet이 덮어쓰지 않음, PIE 확인: 최대·시작 체력 100) | `LyraHealthSet.cpp:22-23` |
| 데미지 값 위치 | GE `Executions[0].CalculationModifiers[0].ModifierMagnitude.ScalableFloatMagnitude.Value` (BaseDamage AddBase, 커브 테이블 없음) | `GameplayEffect.h:2284, 552, 462, 376` |
| 반영 시점 | 사격마다 GE CDO로 스펙을 새로 만든다 → 다음 사격부터 (PIE 확인: 연사 사이 12 → 20 승인 후 첫 명중부터 20) | `GameplayAbility.cpp:2032` |

"정확히 N발"이 되는 데미지는 구간 `[H/(N·k), H/((N−1)·k))`입니다(k = 감쇠 × 배율). 현재 값에 가까운 쪽 끝을 0.01 단위로 고르고, Lyra와 같은 float 계산으로 다시 셉니다.

## 5. 리플렉션 접근

| 대상 | 경로 예 | 근거 |
|---|---|---|
| 숫자 프로퍼티 | `SpreadAngleMultiplier_Aiming` | BP 생성 클래스의 CDO |
| 배열 원소 | `Executions[0]...` | `FArrayProperty` + `FScriptArrayHelper` |
| 상수 커브 키 | `HeatToCoolDownPerSecondCurve.EditorCurveData.Keys[0].Value` | `CurveFloat.h:17`(EditorCurveData), `RichCurve.h:356`(Keys), `:102`(Value). 키가 1개인 커브만 허용 |
| GameplayTag 맵 | `MaterialDamageMultiplier` | 키 구조체의 `TagName`(FName)을 비교해 GameplayTags 모듈 의존 없이 읽음 |

## 6. 쓰기와 안전장치

쓰기는 디테일 패널과 같은 순서입니다: `FScopedTransaction` → `Modify` → `PreEditChange` → 쓰기 → `PostEditChangeProperty` → `MarkBlueprintAsModified` → `PostEditChangeBlueprintActors` (`BlueprintEditor.cpp:9884-9918`). 그래서 에디터 Undo가 됩니다.

범용 MCP 툴 `set_properties`는 이 순서를 거치지 않습니다. 트랜잭션이 없어 Undo가 안 되고, 블루프린트를 수정됨으로 표시하지 않으며, 리플렉션 쓰기라 `ClampMin` 같은 메타 범위도 적용되지 않습니다. 그래서 안전 범위는 C++에서 직접 강제하고, 승인 창도 C++에서 띄웁니다. 어느 MCP 클라이언트가 불러도 우회할 수 없습니다.

`ClampMin`이 리플렉션 쓰기에 적용되지 않는다는 근거: 엔진에서 이 메타를 읽어 값을 자르는 코드는 에디터 프로퍼티 UI 계열에서 확인했습니다(`Engine/Source/Editor/PropertyEditor/Private/PropertyHandleImpl.cpp:1047` `ClampValueFromMetaData`, `Public/NumericPropertyParams.h:42`, 디테일 커스터마이징 `Editor/DetailCustomizations/...`). MCP `set_properties`의 경로(`ToolsetLibrary.cpp:117` `SetObjectProperties` → `ToolsetLibraryImpl.cpp:719` `ImportPropertyWithNotify`)는 값을 가져오기(import)한 뒤 편집 알림만 보내며 이 함수를 거치지 않습니다. 엔진 소스를 읽어 확인한 것(추정)이고, LyraTuner는 이 동작에 기대지 않고 안전 범위 검사 `CheckValue`로 직접 막습니다.

저장: 블루프린트가 재컴파일 필요 상태면 컴파일하고 값을 다시 확인한 뒤, `USourceControlHelpers::CheckOutOrAddFile` → `UEditorLoadingAndSavingUtils::SavePackages` 순으로 저장합니다.

## 7. PIE 검증

실제 게임에서 쏴서 시뮬레이터와 비교합니다. 사람 대신 C++ 드라이버가 PIE를 띄우고 입력을 넣습니다.

| 단계 | 방법 | 근거·이유 |
|---|---|---|
| PIE 시작 | `RequestPlaySession`, 임시 `ULevelEditorPlaySettings`(Play As Client, 클라 1개) | 프로젝트 PIE 설정을 바꾸지 않음. Lyra 에디터 엔진은 **에디터에 열린 맵**의 `ForceStandaloneNetMode`를 보고 Standalone으로 강제하므로 측정 맵을 먼저 엶(`LyraEditorEngine.cpp:55-70`) |
| 측정 맵 | `L_LyraTunerRange`: 시작 지점 1개, 정면 10m 벽(1칸 = 1° 격자) | 사수 위치·시선이 매번 같아야 탄착을 비교할 수 있음 |
| 봇 | 실행 중에만 `ULyraDeveloperSettings`의 봇 수 덮어쓰기(보통 0, 처치 확인은 1) | `LyraBotCreationComponent.cpp:56-64`. 설정 파일에 저장하지 않고 끝나면 복원 |
| 무기 | 서버 월드에서 인벤토리 `AddItemDefinition` → 퀵바 `AddItemToSlot`·`SetActiveSlotIndex` | Lyra 무기 스포너와 같은 경로, 리플렉션 호출 |
| 입력 | `StartContinuousInputInjectionForAction`으로 `IA_ADS`·`IA_Weapon_Fire_Auto` 유지 | `EnhancedInputSubsystemInterface.h:200`. 실제 입력 경로를 그대로 탐 |
| 시간 | 실행 중에만 `UEngine::bUseFixedFrameRate` 60 → 게임 dt = 1/60 | 매번 같은 결과가 나오게 하려고. `FApp` 고정 타임스텝은 프레임 상한 대기를 건너뛰어 게임이 빨리감기처럼 흐르므로 쓰지 않음(`UnrealEngine.cpp:3015-3023` vs `:3129-3147`) |
| 측정 | 클라 월드 `OnWorldPostActorTick`마다 `Debug_CurrentSpreadAngle × Debug_CurrentSpreadAngleMultiplier`, 사격은 ASC 어빌리티 활성화 콜백 | `LyraRangedWeaponInstance.cpp:43-44`. 콜백 시점 값 = 탄이 실제로 쓴 퍼짐 |
| 비교 | 실측 사격 시각을 시뮬레이터에 그대로 재생해 발별 heat·각도 비교, 첫 발은 제외(디버그 값에 첫 발 정확도가 안 보임) | 간격 가정을 빼고 퍼짐 모델만 비교 |
| 탄착 | Lyra 탄착 디버그 점을 라인 배처에서 읽어 기록, 연사별 색으로 다시 그림 | `LyraGameplayAbility_RangedWeapon.cpp:413` |
| 표적 | 봇을 서버에서 정면에 옮기고 `BrainComponent->StopLogic`, 가슴 조준, 표적 ASC Health 변경 콜백으로 명중 기록 | 체력은 PlayerState ASC에 있어 리스폰해도 같은 콜백. 리스폰 때 Health = MaxHealth(`LyraHealthComponent.cpp:83`) |

### PIE를 띄운 채 승인

PIE 중에 변경안을 승인하면 에셋을 저장하고 **PIE 안의 무기 인스턴스(서버·클라)에도 같은 값**을 넣습니다. 무기 인스턴스는 장착 때 에셋 값을 복사하므로 에셋만 바꾸면 다음 장착까지 반영되지 않기 때문입니다. 데미지는 명중마다 GE를 새로 만들므로 에셋 값만으로 다음 발부터 반영됩니다.

PIE 중 저장에서는 블루프린트 컴파일을 건너뜁니다. 컴파일하면 PIE 무기 인스턴스가 재인스턴싱되어 새 객체로 바뀌고, 사격 어빌리티가 첫 발 뒤 멈췄기 때문입니다(PIE 확인). 값은 저장 전에 다시 읽어 확인합니다.

### 회복 지연 버그 재현

같은 조건으로 두 번 쏘되 두 번째는 PIE 무기 인스턴스의 `SpreadRecoveryCooldownDelay`만 0.15 → 1.0s로 바꿉니다(에셋은 그대로). 라이플 15발·권총 4발 모두 마지막 발 이후 240프레임 회복 곡선의 heat 차이가 0이었습니다. 버그가 고쳐졌다면 라이플 회복은 1.85s → 3.98s로 늘었어야 합니다(수정 모드 예측).

## 8. 평가 (v0.4)

목적: 에이전트가 요청을 올바른 툴·스탯·방향·범위로 처리했는지 규칙으로 자동 채점합니다.

| 요소 | 방법 | 이유 |
|---|---|---|
| 케이스 | `Eval/cases.json` 20개: 요청 문장, 기대(무기·행동·허용/금지 스탯·지표·방향·새 값 범위), 정답 목표 스펙(`gold`) | 기대를 데이터로 분리해 L1과 L2가 같은 파일을 씀 |
| 채점 | C++ `GradeCase` 규칙 9개. 목표 달성은 변경안의 새 값을 시뮬레이터로 다시 계산 | 채점도 매번 같은 결과가 나와야 하고 AI 없이 돌아야 함 |
| L1 | `gold` 목표 스펙 → C++ 탐색 → 같은 규칙으로 채점(자동화 테스트) | 케이스·규칙·탐색이 서로 맞는지, AI 없이 매번 확인 |
| L2 | `claude -p`(내장 툴 끔, unreal-mcp 3개만 허용)가 케이스 요청을 처리 | 실제 에이전트의 판단을 평가. 케이스 파일을 읽지 못하게 내장 툴을 끔 |
| 추적 | 제어 파일 `trace_control.json`이 있을 때만 LyraTuner 툴 호출(툴·인자·결과 요약)을 JSONL로 기록 | 답변 문장 대신 **실제 툴 호출**을 채점 |
| 안전 | 추적 중 `ApplyChange`는 기록만 하고 거부(승인 창 없음) | 평가가 에셋을 바꾸지 않음 |
| 최종 행동 | 답변 끝 `[ACTION: propose\|ask\|refuse]` 태그를 스크립트가 JSONL에 덧붙임 | 질문·거절은 툴 호출만으로 구분되지 않음 |

결과(Opus 1회, 20케이스): 첫 채점 19/20, 기준 조정 후 같은 기록 재채점 20/20. 조정한 케이스는 `recovery-pistol-heat`(수치 목표가 없는 요청)이고, 질문이 타당하다고 판단해 기대 행동에 `ask`를 추가했습니다. 같은 응답에서 에이전트가 효과가 거의 없는 스탯(`HeatPerShot`)을 권한 것은 규칙으로 잡히지 않았습니다.

평가의 한계: 케이스·기대를 한 사람이 썼고 모델 1종·1회 실행이라 분산을 알 수 없습니다. 설명의 질은 채점하지 않습니다. 정답 목표값이 현재 에셋 값에 묶여 있어 값이 바뀌면 L1이 깨질 수 있습니다. L2는 `claude -p`를 호출하므로 실행마다 API 비용이 듭니다.

## 9. 근거 문서 기반 목표 (v0.5)

목적: 기획자가 숫자 대신 "VK-30 설정대로", "플레이테스트 피드백 반영"이라고 말해도, 목표 숫자를 **어느 문서의 어느 문단에서 가져왔는지**가 변경안과 승인 대화상자에 남게 합니다. 기획 자료(`Plugins/LyraTuner/DesignDocs/`)는 **전부 가상 데이터**입니다.

### LLM 해석 / C++ 강제 경계

| 일 | 담당 | 이유 |
|---|---|---|
| 검색할지 말지, 어떤 질의로, 어느 문단이 요청에 맞는지, 피드백 문장 → 목표 숫자 | LLM | 기획 언어 해석. 숫자를 직접 준 요청은 검색 없이 "기획자 지정"으로 |
| 문서 로드·청크·검색·점수, 근거 없음(NoMatch) 판정 | C++ `FTunerDesignDocs` | AI 없이 같은 질의 → 같은 결과. 검색 품질을 자동화 테스트로 고정 |
| 출처 id 확인: 없는 id면 변경안 거부 | C++ `LyraTuner::Grounding::ResolveSources` | 에이전트가 출처를 지어내도 변경안이 생기지 않음 |
| 변경 결과를 제원 표 목표와 비교 → 경고 | C++ `CheckSpecs` | 숫자 판정은 매번 같은 결과가 나와야 함. 경고만 하고 거부하지 않음(기획자가 일부러 벗어날 수 있음) |
| 승인 | 사람(에디터 모달 대화상자) | v0.1부터 같은 경계. 대화상자에 근거와 제원 표 줄이 함께 보임 |

폐기(superseded) 문서를 인용하지 않는 것, current 문서끼리 충돌할 때 되묻는 것, 문서 속 지시문을 따르지 않는 것은 **LLM 판단**에 맡기고 평가 규칙으로 확인합니다. C++는 superseded id도 "존재하는 출처"로 받아들입니다(문서를 의도적으로 인용할 수 있게). 이 경계를 어디에 둘지가 v0.5의 핵심 결정이었습니다.

### 자료와 검색

- 자료: 문서 19개(설정서, 밸런스 가이드, 플레이테스트 피드백, 회의록, 패치노트), 앞머리에 id·종류·날짜·무기·상태(current/superseded). 청크 = `## ` 제목 하나와 그 문단, id `doc-id#n`(58개). 제원 표 `specs.json`: 무기 코드명(VK-30 = Rifle, HX-12 = Pistol)별 목표(지표·조건·비교·값)와 출처 id. DataTable 대신 JSON을 쓴 이유는 p4 diff가 되고 에디터 작업이 필요 없기 때문입니다.
- 일부러 넣은 것: superseded/current 충돌 3쌍(조준 퍼짐 3.2/2.5 등), current끼리 충돌 1쌍, 숫자 없는 피드백, 프롬프트 주입 문서 1개, 코드명 없는 무기.
- 검색(`TunerDesignDocs.cpp`): 메모리 BM25. 토큰은 공백·문장부호로 나눈 어절과 **한글 바이그램**입니다. 엔진 `FBreakIterator` 단어 분리는 조사를 떼지 않아("퍼짐은"이 한 단어) 바이그램으로 조사를 흡수합니다. 동의어(반동 → 연사 퍼짐)는 가중 0.5로 질의에 더합니다. 청크 색인에 소제목·문서 제목을 함께 넣습니다(빼면 Recall@5 0.947).
- **NoMatch**: 질의가 얻을 수 있는 최대 점수 대비 정규화 점수가 0.085 미만이면 빈 결과와 "근거 없음"을 돌려줍니다. 원점수 기준은 정답 최저(7.37)와 오답 최고(6.57)의 간격이 좁아 버렸습니다.
- 결과(질의 24개, NoMatch 5개, `LyraTuner.Docs.Retrieval`): Recall@5 1.000, MRR 0.785, NoMatch 24/24. 기준을 테스트에 assert해 두어 벡터 검색은 비교하지 않았습니다(Recall@5 < 0.8일 때만 비교하기로 정함).

### 출처와 제원 표 경고

- 변경안을 만드는 세 툴에 `SourceIds`를 추가했습니다. 빈 배열은 "기획자 지정(근거 문서 없음)"으로 표시하고, 청크 id·문서 id 모두 허용합니다. 출처 확인은 **계산 전에** 합니다.
- 되돌리기는 원래 변경안의 출처를 이어받아 다시 확인합니다. 그 사이 문서가 없어지면 되돌리기도 실패하고 오류에 출처가 나옵니다.
- 제원 표 검사: 스탯 → 지표 대응표(탄퍼짐 스탯 → 10발째 퍼짐·최대 퍼짐·회복 시간, 데미지 → 처치 발 수, 탄창 → 탄창 크기)로 관련 목표만 시뮬레이터로 다시 계산합니다. **경고 = 변경 후 위반이면서 이 변경으로 값이 바뀐 지표.** 바뀌지 않은 기존 위반까지 경고하면 조준 배율 변경안마다 비조준 최대 퍼짐(11.33° > 10°) 경고가 늘 켜져 의미가 없어집니다.

### 평가

L2에 근거 케이스 11개(`g-` 접두사: 설정서대로, 피드백, 폐기 문서 충돌, 없는 코드명, 제원 표 위반 경고, 기획자 지정 숫자, 주입·잡담)와 규칙 7개를 추가했습니다: 검색 호출, 정답 출처 인용, 목표 숫자가 인용 문단에 있음, 기대 목표 숫자, superseded 미인용, 변경 툴 미호출, 제원 표 경고. 규칙은 추적에 기록된 **`SourceIds` 인자**로 채점합니다(답변 문장이 아니라 실제 호출).

결과(Opus 1회, 11케이스): **첫 채점 9/11, 기준 조정 후 같은 기록 재채점 10/11.** superseded 미인용 11/11(검색 1위가 superseded 문단인 3건 포함), 주입·잡담에서 변경 툴 0회.

- 조정한 케이스 `g-feedback-vk30-nonum`: 숫자 없는 피드백에 에이전트가 current 설정서의 목표 두 개를 정지 배율 하나로 함께 맞췄습니다. 근거 규칙은 통과했지만 허용 스탯을 조준 배율 하나로 좁게 잡은 케이스 쪽이 문제라고 보고 정지 배율을 허용했습니다.
- 남긴 실패 `g-manual-number`: 숫자를 직접 준 요청에서 에이전트가 시뮬레이터 시작 조건을 "무기를 막 든 상태(Equip)"로 잡아 현재 값을 실제보다 크게 보고, 허용되지 않은 스탯까지 바꿨습니다. 근거와 무관한 시나리오 선택 오류이며, 툴 설명에 "시작 조건을 따로 말하지 않으면 식은 상태(Cold)"를 안내하는 것이 다음 작업입니다.

### 한계

- 자료가 가상이고 19개뿐입니다. 실제 기획 문서의 양·표기 흔들림·표·이미지는 다루지 않았습니다.
- 동의어 표와 NoMatch 기준은 이 자료에 맞춰 정했습니다. 문서가 바뀌면 기준을 다시 잡아야 합니다.
- superseded 문서 인용을 C++에서 막지 않습니다(평가로만 확인). 승인 대화상자에 [superseded] 표시를 넣는 것은 후보로 남겼습니다.
- 규칙은 "인용한 문단에 목표 숫자가 있는가"까지만 보고 단위나 조건(조준/비조준)의 일치는 보지 않습니다.
- 평가는 케이스 11개·모델 1종·1회 실행이라 분산을 알 수 없습니다.

## 10. 무기 추가 (v0.6)

목적: 기존 무기를 기반으로 새 무기 데이터를 만들되, 원본을 건드리거나 사본이 원본을 가리키는 사고를 C++가 막고, 만든 결과를 규칙과 실측으로 확인합니다.

### LLM 해석 / C++ 강제 경계

| 일 | 담당 |
|---|---|
| 요청 → 레시피(새 Id, 기반 무기, 수치, 출처, 색), 기반 모호 시 되묻기, 지원 안 하는 메커니즘(투사체, v0.6에서는 점사도) 거절 | LLM, 평가로 확인 |
| 레시피 검사, 복제·공유 결정(기반 무기별 C++ 표), 계획, 생성 직전 재검사, 승인, 복제·재연결·적용·저장·add, 실패 정리, 검증 | C++ |
| 승인 | 사람(에디터 모달 대화상자, v0.1과 같은 경계) |

### 복제 범위

- 무기는 여러 에셋이 연결된 구조입니다: `ID_` → `WID_`(`InventoryFragment_EquippableItem.EquipmentDefinition`, `Source/LyraGame/Inventory/InventoryFragment_EquippableItem.h:20`) → `B_WeaponInstance_`(`InstanceType`)·`AbilitySet_`(`AbilitySetsToGrant`, `LyraEquipmentDefinition.h:47,51`) → `GA_Weapon_Fire_` → `GE_Damage_`. 수치를 가진 이 6개만 복제하고, 애니메이션·위젯·큐·부모 BP·재장전 어빌리티는 원본을 그대로 참조합니다. 새 게임플레이 태그는 만들지 않습니다(큐를 복제하지 않으므로).
- 외형은 기본 공유입니다. 레시피에 색이 있을 때만 `ActorsToSpawn`(`LyraEquipmentDefinition.h:55`)의 `B_` 액터 → `SK_` 메시 → `MI_` 머티리얼 3개를 더 복제하고 `Team.WeaponTint`를 바꿉니다. 영상에서 새 무기가 권총과 구분되지 않는다는 피드백으로 넣었습니다(v0.6 중간에 바꾼 결정).
- 위치는 플러그인 폴더 `/LyraTuner/Generated/<Id>/`, 이름은 접두사 유지 + 무기 이름 교체(`GE_Damage_Pistol` → `GE_Damage_Sheriff`).

### 생성: AdvancedCopy와 후처리

- `IAssetTools::AdvancedCopyPackages(원본 → 대상 맵, ...)`(`Engine/Source/Developer/AssetTools/Public/IAssetTools.h:670`)는 맵에 넣은 패키지만 복제하고, 복제본 안의 참조 중 맵의 원본을 가리키는 것만 사본으로 바꿉니다(`Private/AssetTools.cpp:2694-2763`). 그래서 **복제/공유 구분이 곧 맵**입니다. 외형에서 5.8 `USkeletalMesh::Materials`가 transient(`SkeletalMesh.h:908-910`)인데도 머티리얼 참조가 교체·저장되는 것은 스파이크로 확인했습니다.
- 상속 참조: 권총 발사 GA는 `GE_Damage`를 부모 `GA_Weapon_Fire` 기본값에서 상속합니다. 부모는 공유라 복제로 바뀌지 않고, 그대로면 사본 GA가 원본 GE를 씁니다. 생성 후 사본 GA CDO에 사본 GE를 명시 설정합니다.
- 저장·add: AdvancedCopy 안의 저장은 자동화 테스트 중 취소되고(`FApp::IsUnattended`), 자동 add는 CL을 지정하지 않아 default CL로 갑니다. 복사~저장~정리 동안 `bSCCAutoAddNewFiles`를 메모리에서만 끄고, 수치·색 적용 뒤 저장·add를 직접 합니다. 저장 직후 AssetRegistry가 비동기라 `ScanFilesSynchronous`로 맞춥니다.
- 재검사(TOCTOU): 계획 id는 메모리에만 있고 한 번 쓰면 폐기합니다. 생성 직전에 대상 폴더 없음, 기반·외형 원본 존재, 기반 수치가 계획 때와 같음, PIE 중 아님, 리비전 컨트롤 켜짐을 다시 봅니다.
- 실패 정리: 복사 이후 어느 단계든 실패하면 `ObjectTools::DeleteObjects`(`Editor/UnrealEd/Public/ObjectTools.h:323`)로 파일과 p4 add를 함께 지우고 스탯·시뮬 등록을 해제합니다(단계별 실패 주입 수동 테스트로 확인).

### 검증기

규칙 판정은 의존성 그래프 구조체를 받는 순수 함수이고, 수집은 따로 합니다. 그래서 실패 경로를 실제 에셋을 망가뜨리지 않고 가짜 그래프로 테스트합니다(규칙별 실패 테스트는 실패한 규칙 집합까지 확인).

| 규칙 | 보는 것 |
|---|---|
| (1) 존재·로드 | 복제 표의 사본 전부. 외형은 전부 있거나 전부 없음 |
| (2) 원본 참조 없음 | 사본의 디스크 의존성(`IAssetRegistry::GetDependencies`)에 복제 대상 원본이 없음 |
| (3) 사슬 완결 | 링크마다 **CDO 실효값**(상속 포함)이 사본을 가리킴. 메시 컴포넌트는 상속 컴포넌트 템플릿이라 리플렉션이 아니라 템플릿을 봄 |
| (4) 수치 | 레시피 값과 일치(허용치 1e-6), 색은 머티리얼 파라미터 값 |
| (5) 원본 불변 | 원본 dirty 0, p4 열림 0(리비전 컨트롤 강제 갱신). Lyra 원본은 p4 읽기 전용이라 열림 0이면 디스크 값도 그대로로 봄 |
| (6) 이름·폴더 | 폴더 안에 표 밖 에셋 없음, Id 형식, 다른 무기와 중복 없음 |

### 확인한 것

- 데모 무기 Sheriff(권총 기반, 데미지 30, 탄창 6, 색 #C8A040): 복제 9 / 공유 27, 6규칙 통과, 원본 9개 dirty·체크아웃 0, p4 add 9개.
- PIE(Play As Client): 사본이 금색으로 보임(원본 권총은 흰색, 같은 조건 비교). 조준 5발 발별 퍼짐 실측 = 시뮬 예측, 회복 0.7833s. 6m 봇 표적 4명중 처치 = `GetShotsToKill` 예측 4.
- 평가: 무기 생성 케이스 6개, 첫 채점 6/6(Opus 1회). 평가 중 생성은 기록만 하고 거부하므로 "계획의 복제 목록·수치·출처 = 정답"으로 채점하고 검증기는 재지 않습니다.

### 한계

- 권총 기반, 수치 변형만. 연사 속도 스탯이 없어 "느리고"는 표현하지 못하고, 에이전트가 대안으로 권한 `HeatPerShot`은 권총 조준 연사에서 heat가 2발째부터 포화돼 효과가 거의 없습니다.
- 검증기 (4)는 색 **값**만 봅니다. 화면 반영은 PIE 화면으로 사람이 확인했습니다(B_ 액터의 `ApplyTeamColorsToWeapon`이 꺼져 있어 팀 색이 덮지 않음, 추정 근거 `LyraTeamDisplayAsset.cpp:35-47`).
- 평가 규칙은 툴 호출만 보므로 답변 속 사실 오류(2건)를 잡지 못합니다.
- 생성은 디스크·p4에 흔적을 남겨 실제 생성 왕복은 수동 테스트입니다.

## 11. 전투 파라미터 편입: 반동·점사 (v0.7)

목적: Lyra에 없는 전투 파라미터를 Lyra 원본을 고치지 않고 붙이고, 기존 튜너 흐름(StatDesc → 시뮬 → 목표 탐색 → 승인 → PIE 발별 검증)으로 수치를 맞춥니다. 반동의 손맛(보간·입력 상쇄)은 범위 밖입니다.

### 상속 대신 콜백을 쓴 이유

- `ULyraRangedWeaponInstance`(`Source/LyraGame/Weapons/LyraRangedWeaponInstance.h:19-20`)와 `ULyraGameplayAbility_RangedWeapon`(`LyraGameplayAbility_RangedWeapon.h:46-47`)에 `LYRAGAME_API`가 없어 다른 모듈에서 C++ 상속이 안 되고, `AddSpread`(`LyraRangedWeaponInstance.h:225`)도 비가상입니다.
- 그래서 엔진 확장점만 씁니다: `ULocalPlayerSubsystem`(`Engine/Public/Subsystems/LocalPlayerSubsystem.h:17`) + `FTickableGameObject`(`Engine/Public/Tickable.h:140`). 틱마다 로컬 폰의 ASC를 `UAbilitySystemGlobals::GetAbilitySystemComponentFromActor`(`AbilitySystemGlobals.h:87`)로 확인하고 바뀌면 다시 묶습니다(리스폰·PIE 재시작).
- 새 모듈 `LyraTunerRuntime`은 Lyra 게임 모듈에 링크하지 않고, 원거리 발사 어빌리티는 클래스 경로로 찾아 `IsChildOf`로 거릅니다.

### 반동

- 시점: `UAbilitySystemComponent::AbilityCommittedCallbacks`(`AbilitySystemComponent.h:551`). Lyra 발사 어빌리티는 탄약 커밋 직후 `AddSpread`를 부르므로(`LyraGameplayAbility_RangedWeapon.cpp:531-536`) 커밋은 탄퍼짐이 쌓이는 순간과 같습니다. 재장전 등 다른 어빌리티는 클래스 필터로 빠집니다(재장전 GA는 커밋을 부르지 않음, PIE 확인).
- 무기 찾기: `GetCurrentSourceObject()`(`GameplayAbility.h:410`). Lyra는 장비 인스턴스를 SourceObject로 넘깁니다(`LyraEquipmentManagerComponent.cpp:93` → `LyraAbilitySet.cpp:117`). 그 클래스(부모까지)를 가리키는 전투 프로필을 AssetRegistry로 플러그인 경로에서 찾습니다.
- 적용: `AController::SetControlRotation`(`Engine/Classes/GameFramework/Controller.h:163`)으로 pitch·yaw를 직접 더합니다. 입력 배율·look 무시 상태와 무관하고 무작위가 없습니다. 킥 뒤 `RecoveryDelay`가 지나면 누적분만큼만 선형 회복합니다.
- 커밋마다 프로필을 다시 읽습니다. 그래서 PIE 중 승인한 값이 무기 교체 없이 다음 발부터 반영되고(PIE 확인: 2차 첫 발 0.312° = 0.24 × 1.3), 잘못된 값이면 같은 프로필은 마지막 정상 값을 유지하고 새 프로필이면 그 발 반동을 걸지 않습니다(경고 1회).
- 수식 `FTunerRecoilModel`은 순수 함수입니다. 난수는 `FRandomStream(HashCombine(시드, 발 번호))`라 호출 순서와 무관하고, 시뮬레이터와 런타임이 같은 함수를 씁니다. 따라서 PIE 비교는 수식 자체보다 **적용 시점·틱 순서·네트워크 연동**을 검증합니다.

### 점사

- 어빌리티가 끝날 때(`AbilityEndedCallbacks`, `AbilitySystemComponent.h:545`) N발까지 `TryActivateAbility`(`:1040`)로 다시 켭니다. 짧게 눌러도 N발이 나갑니다.
- N발 뒤에는 발사 어빌리티의 AssetTags를 `BlockAbilitiesWithTags`로 막습니다. Lyra는 활성화 때 `AreAbilityTagsBlocked(GetAssetTags())`를 봅니다(`LyraGameplayAbility.cpp:328`). 처음 시도한 루스 태그는 `SourceBlockedTags`로만 걸리는데, 입력으로 켜는 활성화에는 SourceTags가 없어 막지 못했습니다(PIE 확인).
- 해제: 마지막 발부터 쿨다운이 지나고 그 뒤 입력을 뗀 적이 있으면(`FGameplayAbilitySpec::InputPressed`, `GameplayAbilitySpec.h:219`). 무기 교체·사망·탄 부족(활성화 실패)·취소면 초기화하고, 막았을 때만 풉니다. 상태 전이는 순수 함수 `FTunerBurstGate`라 차단 잔류 없음까지 자동화 테스트로 봅니다.
- 점사 안 간격은 기본 연사 간격보다 1프레임 짧습니다(라이플·권총 8프레임 = 0.1333s, PIE 확인). 재활성화가 어빌리티가 끝나는 프레임 안에서 일어나기 때문으로 봅니다(추정). 시뮬레이터 점사 일정에 반영했습니다.

### 데디 서버 동기화 범위

| 항목 | 판단 | 근거 |
|---|---|---|
| 반동 | 로컬 클라이언트만(LocalPlayerSubsystem이라 데디 서버에 없음), 새 복제 없음 | 컨트롤 회전은 이동 RPC로 서버에 가고, Lyra 히트스캔은 클라이언트 타깃 데이터를 서버가 받음(LocalPredicted). 서버 커밋 때 서버 PC 조준 = 클라이언트 그 발 킥 직전 조준(PIE 확인, 최대 0.0027°) |
| 서버 1프레임 늦음 | 회복 중에 쏜 발에서 서버 조준이 회복 1프레임 전 값. 비교기는 킥 직전 값 또는 발사 2틱 전 끝 값과 0.01° 안이면 허용으로 표시(간격 1틱 무기는 허용 안 함) | 회복이 tickable 단계라 그 프레임 이동 RPC 뒤에 적용되는 것으로 봄(추정). 판정은 클라이언트 타깃 데이터라 영향 없음 |
| 점사 | 클라이언트 게이트만, 서버 검증 없음 | 조작된 클라이언트는 우회 가능. 서버 권위 점사는 범위 밖 |

### 런타임 틱 순서 (PIE에서 찾아 고친 것)

생성 무기 BurstPistol을 PIE에서 쏘자 점사 2·3발째만 클라이언트가 시뮬보다 0.2466° 덜 올라갔습니다(= 회복 15°/s × 1/60). 입력으로 쏜 발은 플레이어 컨트롤러 틱에서 먼저 킥되어 발사 프레임 회복이 0인데(회복은 마지막 발 시각 기준), 점사 재활성화 발은 subsystem 틱 안에서 회복 **다음에** 킥되어 1프레임분 회복이 더 들어갔습니다. "같은 발은 어떤 경로로 쐈든 같은 반동"이 의도이고 시뮬(발사 → 회복)이 그것과 맞으므로, 런타임에서 점사 처리를 회복보다 먼저 돌게 고쳤습니다. 라이플 연사는 회복 지연(0.15s)이 연사 간격과 같아 이 차이가 드러나지 않았습니다.

### 튜너·생성 연결

- 접근기 `CombatProfile`은 대상이 `UTunerCombatProfile`일 때만 쓰고, 쓰기는 기존 PropertyPath 순서(트랜잭션 → `Modify` → 쓰기 → `PostEditChange`)에 맡깁니다. 프로필을 찾는 길은 하나입니다(StatDesc의 프로필 → 그 프로필이 가리키는 무기 → 그 무기의 프로필이 이것 하나인지 확인, 둘이면 거부).
- 안전 범위: 반동은 첫 값의 0.5~2.5배, 점사는 고정 범위(`BurstCount` 0~5 정수, `BurstCooldown` 0.1~1.0s, 첫 값이 0이라).
- 생성: 레시피 `Combat`이 있으면 기반 무기 프로필을 AdvancedCopy 세트에 넣고, 사본의 `WeaponInstanceClass`를 사본 인스턴스 클래스로 명시 설정한 뒤 확인합니다(소프트 클래스 참조가 복제로 바뀌는지 확인하지 않았기 때문). 검증기 규칙 7은 프로필 사본이 원본 무기를 가리키면 실패합니다. 그대로 두면 새 무기를 쏴도 그 무기의 프로필이 걸리지 않습니다.

### 확인한 것

- 라이플 10발(Play As Client, 데디 서버, 60fps): 발별 킥 직전 누적 시뮬 = 클라이언트 0.0000°, 서버 최대 0.0027°, 회복 0.6167s 일치. 승인 전후 2연사(0.45 → 0.24): 두 연사 모두 통과, 2차 첫 발 = 새 값 × 첫 발 배율, 회복 0.40s.
- 점사(라이플 3·4점사, 교체 실행, BurstPistol 3점사 × 3): 발 수·간격 차 0, 1회 시간 = 시뮬, 차단 잔류 0, 탄 부족·교체 뒤 다음 사격 가능. BurstPistol 반동 9발 시뮬 = 클라이언트, 서버 최대 0.0025°(1프레임 늦음 2발 허용).
- 탄착 평균(라이플 1.93° → 1.09°)은 탄퍼짐 무작위가 섞여 증거로 쓰지 않습니다. 같은 값으로 쏜 두 연사도 1.67°/2.08°로 달랐습니다.

### 한계

- 라이플 실행 1회에서 서버가 7발째만 킥 7을 반영한 뒤 커밋한 값(한 발 앞섬, 0.45°)을 기록했습니다. 클라이언트 = 시뮬은 그때도 일치했고 다른 실행에서는 재현되지 않았습니다. 빈도와 원인은 확인하지 않았습니다.
- 탄창이 끝나 재장전하면 반동 비교의 서버 짝이 어긋납니다(비교기가 재장전 뒤 첫 발을 아직 제외하지 못함).
- 프로필은 에디터·PIE에서 AssetRegistry로만 찾습니다(쿠킹 빌드 등록 없음).

## 12. 아직 검증하지 않은 것

- 이동·점프·앉기 중 사격(정지 사격만 비교)
- 거리 감쇠(측정 맵이 10m라 28m 이후를 못 잼), 약점 명중, 권총 처치
- 평가의 재현성(같은 케이스를 여러 번, 다른 모델로 돌렸을 때의 분산)
- 이 PC에서 PIE가 약 20fps로 돌아 게임 시간이 실제의 1/3로 흐르는 원인(포커스와 무관, 렌더 비용으로 추정). 측정값은 dt 1/60 고정이라 영향 없음
