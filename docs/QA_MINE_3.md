# 3차 QA — 광산 구조 신호 정상 입력 플레이

2026-12-14 · `iss06_QA` · 기존 Release `GameCore.lib`에 연결한 입력 드라이버 (고정 60 Hz, 숨김 GLFW 창, 격리 LOCALAPPDATA). 게임 소스·상태 및 플레이어 위치를 강제로 변경하지 않았다. 실제 게임의 `GameCallbacks::KeyDown/KeyUp`, `Update`, `Draw`로 진행했다. 디버그 단계 전환이나 저장 데이터 편집을 사용하지 않았다.

## 도달 범위와 재현

| 단계 | 결과 | 재현/증거 |
|---|---|---|
| 신게임 → 자택 단말 조사/수락 → 야외 → 리아 대화 → 관측소 신호 기록/하강 → 리아 귀환 및 광산 임무 수락/동행 | 통과 | `build/qa-mine3b/commands.txt`의 처음 143행 및 `stdout.log` MARK; 기존 `qa-mine3` 이동 재생과 같은 위치/프레임 확인 |
| 광산 경로 이동 | 통과 | `mine3-route` 약 265m → `mine3-mine-leg1` 221m → leg2 138m → leg3 49m → leg4 9m → `mine3-entrance` 약 5m |
| 안내 5m 위치에서 E | 진입 미충족 (결함 확정 아님) | `mine3-entrance.bmp`, `mine3-entered.bmp`: 바위 옆에 위치하며 E는 대상 없음 안내. `Game.cpp`는 실제 구면 거리 ≤ 5m, V는 정수 근삿값으로 표시한다. |
| 입구 바위 우회 및 E, 정상 대화 진행 | 통과 | 앞선 지점에서 SD 22f, D 45f, WA 22f(각각 키 해제 후 15f, V, E/15f). 처음 두 시도 6m, 세 번째 3m. E로 장비 안내 대화 시작, Enter로 승인 후 아래 광산 화면 도달. |
| 광산 진입 | 통과 | `mine3b-entry-dialogue-confirm.bmp`, frame 6090, 위치 `(8.5,9.5)`는 게임 진입 처리 결과, 지역 `mq00_mine`. HP 100, 회복키트 3, 구조 0/12, 광맥 0/20, 정예 0/3. 목표가 ‘주 갱도 끝의 비상 배전반에서 전력 우회 [E]’로 변경. |

## 증거 파일

- `build/qa-mine3b/commands.txt`, `stdout.log`, `captures/mine3b-approach1.bmp`, `mine3b-approach2.bmp`, `mine3b-approach3.bmp`, `mine3b-attempt3.bmp`, `mine3b-entry-dialogue-confirm.bmp`
- g02 드라이버는 F 입력을 허용하지 않아 광산 진입 후 `tap f`에서 드라이버 예외로 종료(코드 1). 이는 게임 오류가 아닌 시험 도구 제한이다. F, Q 및 마우스 입력을 허용하는 기존 extended 드라이버를 별도 격리 세션 `build/qa-mine3c`에서 동일 명령으로 재생하여 내부를 추가 검증한다.

## 결함 후보 / 미검증

- 5m 안내는 반올림되어 판정 경계의 외부에서도 표시될 수 있으므로 약 3m 위치에서 정상 입장 확인. 입구 진입 자체를 차단 결함으로 기록하지 않는다. 다만 E 안내에 정확한 상호작용 가능 상태를 반영하는 UX 개선 여지는 있다.
- 배전반, 광산 통로/광맥, 생존자 구조 및 귀환, 보스/좌표/수집과 후속 임무 완료는 현재 별도 확인 필요.

## 추가 정상 입력 검증 — qa-mine3c (extended 드라이버)

| 조작/항목 | 실제 결과 및 증거 |
|---|---|
| F 스캐너 | 입구에서 원형 스캔 및 재충전 HUD. 통로에서 구조 신호와 광맥 거리 핀, 반향 감지 ‘비상 배전반 (동쪽 약 79m)’ → 이후 약 67m까지 접근. `mine3b-mine-scan.bmp`, `mine3c-leg3.bmp`, `mine3c-retreat-scan.bmp` |
| M 탐험 지도 | 입구 직후 미탐험 지역은 검정, 출구와 플레이어만 표시. S 이동 뒤 탐험한 띠 형태가 추가됨. `mine3b-mine-map.bmp`, `mine3c-map-south2.bmp`, `mine3c-map-leg3.bmp` |
| 이동/교전 | S 60f → S 180f → SA 180f로 통로 진입. 바위·벽을 피해 진행할 때 적이 접근하며 HP100→80. 여러 적이 근접하고 코너 바위에 움직임이 제약되어 배전반 도달 전 회복 소모. 최종 탐사 위치 MARK `(22.83997,35.83999)`, 구조 신호 약 27~30m까지 접근, 처치/구조/귀환 모두 0. |
| 장비 선택 | Q 홀드로 방사형 메뉴, 마우스 가리키기 및 Q 해제로 권총 장착. `mine3c-weapon-wheel.bmp`, `mine3c-pistol-hover.bmp`, `mine3c-selected2.bmp` (첫 선택은 맨손 유지, 두 번째 시도는 가리킨 뒤 5f 동안 호버를 확인하고 Q를 해제해 성공. 최초 실패 원인은 미확정). |
| 공격/재장전 | 마우스 좌클릭 홀드 권총 탄약 12→2, R 재장전 이후 12/12 확인. `mine3c-fire3.bmp`, `mine3c-reload2.bmp`, `mine3c-retreat1.bmp`. 적 처치 성공은 확인하지 못함. |
| 회복 | G로 +45 HP 알림 및 키트 각각 1 감소. 세 키트 소진(0), HP11 위험/키트 없음. `mine3c-retreat1.bmp`, `mine3c-leg4.bmp`. |
| 사망 및 의료소 복귀 | Space, S 120f로 탈출 시도 중 사망, 헤일로 의료소로 게임이 정상 복귀시킴. 300f 뒤 정지 UI `ui=9`, 레벨 -0·크레딧 -100·부품 -0 및 조사 기록 유지 안내. `mine3c-escape2.bmp`, `mine3c-recovery-screen.bmp` |
| 재도전 가능 상태 | Enter 계속하기 → 정상 HUD HP100, 400 Cr(기존 500 Cr), 키트 0, 권총 12/12. J 조사 기록은 기존 단말/전망대 기록 및 비상 배전반 목표 유지. V는 광산 입구 이동 [E], 약 257m와 지상 경로 표시. `mine3c-recovery-continue.bmp`, `mine3c-post-recovery-journal.bmp`, `mine3c-post-recovery-route.bmp`. |

### 체감 및 미완 사유

- 초기 탐사는 시야 제한, 지도 미탐험 영역, V의 목표 문구(목표까지 방향 화살표는 보이지 않음)로 통로 선택이 어려웠다. 대신 F는 동쪽 및 거리와 구조/광맥 신호로 방향 추정을 돕는다. 정상 입력으로 경로를 탐색하는 과정에서 바위/벽 코너에서 추격 적 여러 마리를 만났고, 실제 조준/공격 실험으로 회복 키트가 모두 소진되어 전력 우회 전 사망했다. 이 단일 플레이로 난이도 결함 또는 몬스터 처치 불가라고 단정하지 않는다.
- 다음 재시도 시작점은 헤일로 의료소 복귀 종료 상태(광산까지 257m, HP100, 크레딧400, 키트0, 권총 장착/12발). 재도전은 임무 기록 유지와 지상 경로까지 확인했으며 광산 재입장 자체는 미실행. 의료소 복귀 전 단계 변경 없음(`mine_stage=3`, BypassPower).
- 재도전 시 회복품 조달, 진입 직후 권총 장착, 스캔 정보를 통한 우회 경로 탐색, 적 접근에 앞서 오른쪽 마우스 조준/회피 및 재장전을 검증하는 것이 다음 순서. 비상 배전반 전력 우회, 광산 구조/생존자 인도, 광맥/정예, 보스/좌표 수집과 임무 종료는 미검증으로 남는다.
- 입력 증거: `build/qa-mine3c/commands.txt`, `stdout.log`, `stderr.log`, 전체 `captures/` 및 `exit-code.txt` (정상 종료 코드 0, stderr 비어 있음). `qa-mine3b`의 입장 성공을 독립적으로 재현한 뒤 진행했다.


