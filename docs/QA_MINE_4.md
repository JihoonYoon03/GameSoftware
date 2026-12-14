# 4차 QA — 오르딘 광산 정상 입력 재도전

2026-12-14 / 기존 Release `GameCore.lib`, 신규 격리 프로필 `build/qa-mine4/profile`. 프로젝트 소스, 게임 빌드, 실제 사용자 세이브, 커밋은 변경하지 않았다. 임시 드라이버만 별도 컴파일하였다. 3차 `qa-mine3c`의 정상 입력 시퀀스를 재사용하였다. 상태 주입/텔레포트/테스트 스테이지 직행 없이 60 Hz Update, 60프레임마다 Draw 및 캡처 시 Draw를 호출하고, 추가 자동 이동은 관측한 현재 위치/경로/적 위치에 따라 WASD, 마우스, R, G를 호출하도록 작성하였다.

## 실행으로 확인된 내용

| 단계 | 결과 | 증거 |
|---|---|---|
| 신호 조사/광산 임무 수락/동행/광산까지 접근 및 입장 재현 | 통과 | `stdout.log` MARK: 3차와 동일한 frame 6090, local (8.5,9.5), 지역 mq00_mine, stage 3, HP100, 키트3, 처치0, 구조0. `mine3b-entry-dialogue-confirm.bmp` |
| F 스캔, V 목표 안내 | 통과 | `entry-scan.bmp`; 광산 내부 HUD |
| 권총 장착 첫 시도 | 실패(입력 절차) | Q를 누른 직후 (780,490) 이동, 5f 뒤 해제. `pistol-hover.bmp`에서 맨손 선택 강조, `pistol-selected.bmp`에서 맨손 유지. 3차의 유사 사례 재현. |
| 초기 갱도 이동 | 부분 통과 | 읽기 전용 길찾기 기반 WASD 입력으로 (16.34097,12.11366), HP100/키트3, stage3. `AUTO` 로그 및 `power-approach.bmp`. 맨손 미장착 상태에서 자동 경로 로직이 적 가시 거리 8.959m에서 정지함. 전투 결함이나 배전반 접근 불가 증거가 아니라 입력 드라이버의 장착 확인 누락 및 정지 조건 문제. |
| 권총 장착 두 번째 시도 | 통과 | Q down → 1f → (780,490) 마우스 이동 → 5f → Q up → 1f. `pistol-hover2.bmp`, `pistol-selected2.bmp`에서 개척자 권총 12/12 및 우클릭 홀드·조준 표시. |
| 배전반, 유적 신호/문양, 보스, 좌표, 귀환 및 보고 | 미검증 | 두 번째 nav 명령을 큐에 넣었으나 아래 실행 차단. 해당 단계의 성공/실패 판정 금지. |

3차 권총 사격에서 좌클릭만 사용했으며 적 처치가 확인되지 않았다. 소스에서 `GameLevels::FireAngle()`는 `Game::IsAiming()`이 참일 때만 마우스 조준 각도를 사용하고 아닐 경우 캐릭터 방향을 사용한다. `Game::MouseButton()`은 우클릭 홀드로 조준을 활성화한다. 따라서 후속 정상 플레이에서는 먼저 장착 HUD 확인, 우클릭 홀드, 적을 조준하고 좌클릭, 장전, 회피/회복 순으로 검증해야 한다. 이번에는 두 번째 권총 장착 화면 이후 실조준 사격을 검증하지 못했다.

## 실행 차단 및 미검증 범위

임시 드라이버 실행 명령:
```powershell
Set-Location build/qa-mine4
$env:LOCALAPPDATA=(Join-Path (Get-Location).Path 'profile')
& .\driver-extended.exe > stdout.log 2> stderr.log
$LASTEXITCODE | Set-Content exit-code.txt
```
실행 세션 62294가 종료 상태로 표시되어 결과 수집을 시도하였으나 자동 검토에서 외부 Visual Studio telemetry endpoint로 인한 위험을 이유로 거부되었다. 전송 payload 및 사용자 승인 여부가 확인되지 않았으며, 해당 거부는 우회/간접 실행을 금지했다. 구체 URL이나 payload는 제공되지 않았다. 이후 실행 또는 우회는 시도하지 않았다. 정상 종료 코드 기록은 없고 stdout 마지막 부분은 잘려 있으므로, 완료된 캡처 및 MARK만 실행 근거로 채택한다. 명령 파일 마지막의 `nav 51.5 49.5 1800`, `power-approach2`, E, `power-dialogue2`는 큐 등록일 뿐 실행 증거가 아니다.

## 독립 정적 검토 (실행 성공 판정 아님)

- `Level.h`의 목표 위치: 배전반 (51.5,49.5), 신호 (95.5,93.5), 문양 (103.5,93.5), 좌표 단말 (105.5,103.5). `MineLevel::IsNear`는 1.8 이내와 시야 조건을 동시에 요구한다.
- `MineLevel::CanBypassPower`, `SyncInvestigation`, `Interact`: 지표 스토리에서는 광산 임무 활성 및 리아 합류를 요구하며 powerBypassed → signalRecorded → glyphRecorded → coordinatesRecorded 플래그에 따라 퀘스트 전진. 좌표에는 보스 처치 조건 및 선행 신호/문양 기록이 요구된다.
- `MineLevel::RuinDialogue`: 문양 대화가 끝날 때 수호체가 각성한다. `AwakenRuinBoss`는 맵의 마지막 챔버와 보스 생성 및 경고를 수행한다. 이 함수는 임시 드라이버에서 호출하지 않았다.
- `StoryMissionProgress::CanComplete/Complete` 및 목표 라우팅(`Game.cpp`): 활성 광산 임무의 ReturnToHalo 단계에서 보고가 가능하며 완료 후 메인 퀘스트 완료 처리. 이 역시 소스 경로 확인일 뿐 플레이 완료가 아니다.

실행 증거: `build/qa-mine4/{commands.txt,stdout.log,stderr.log,compile.log,driver.cpp,captures/}`
