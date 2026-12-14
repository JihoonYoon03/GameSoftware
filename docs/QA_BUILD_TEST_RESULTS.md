# 《침묵하는 관문》 빌드·자동 검사 실행 기록

2026-12-14 · `iss06_QA` · 실행 담당 · [QA 총괄](QA_OVERVIEW.md) / [체크리스트](QA_CHECKLIST.md) / [기존 검사 범위](QA_TEST_COVERAGE.md)

## 1차 기준 빌드 — `712c72f46de6d2ace1c498e3160a2a39bc58f6a5`

**등록 CTest 26/26 통과, 추가 검사 9/10 통과(실패 재현 2/2), 보조 검사 5/7 통과. 전체 QA 판정은 보류.**

- 빌드 시작 당시 추적 소스 변경 없음. 테스트 중 다른 담당자의 수정이 시작되었으므로 이 결과는 기준 빌드에만 적용된다. 실행 파일 및 리소스 SHA-256을 기록하고 기준 실행 파일/배포 리소스를 보존했다. 등록 CTest 종료 후 확인한 실행 파일 해시 차이 0개.
- 환경: Windows NT 10.0.26300.0, AMD64 Family 26 Model 68 / 논리 프로세서 16개, RTX 5080(OpenGL 벤치마크 기록). CIM 조회 권한 제한으로 OS 세부 및 GPU 드라이버 조회를 완료하지 못했다.
- CMake Release x64: `cmake --build build/opt-x64 --config Release --parallel 1 -- /nr:false` 성공(77초). 첫 무제한 병렬 시도는 `Checking File Globs` 이후 산출물 변화가 없어 중단했다. 재시도 빌드 경고 C4244 27, C4305 2, C4005 3, D9025 19(테스트 assertion을 켜는 `/UNDEBUG`에 의한 재정의). 오류 없음.
- 리소스 팩 v4: 690 assets, 395122 triangles, 351 animation clips. 매니페스트 SHA256 `F226A7C1FC6913DD1CC54898B09E39E612FF3F9D35DDAAAB7CD0608B75DB0A3B`.
- 로그 위치(프로젝트 루트 기준): `build/qa-execution-20261214-712c72f/`. 세부 판정 `all-ctest-results.csv`, `standalone-results.csv`, 실행 기록 `.log`, JUnit `.xml`, 캡처 목록 `all-capture-inventory.csv`. 기존 CTest 임시 로그 및 캡처는 `pre-run-archive/`에 보존했다.

### 등록 CTest 및 추가 자동 검사

|분류|실행/통과|실제 증거|
|---|---:|---|
|기본 CTest(렌더 2개 분리)|24/24|`ctest-core.log`, `ctest-core-detailed.log`, `ctest-core.xml`. Gameplay 151.38초, WorldGeneration 122.94초(69,452 checks).|
|RenderingWGL / RenderingGLFW|2/2|`ctest-render.log`, `ctest-render.xml`. 각각 38.33/37.99초, 각 126개 결과 파일.|
|X1 절차 도시|1/1|5.50초, `extra-cpu.log`.|
|X2 Stage3Verify|0/1|21.22초 실패; 별도 새 테스트 프로필 재시도 18.86초 동일 실패. `extra-cpu.log`, `X2-retry.log`.|
|X3 프로세스 간 저장·복원|2/2|쓰기 4.56초, 읽기 3.23초. `checkpoint/fixture.sav`, `extra-cpu-detailed.log`.|
|X4 Stage3 렌더|1/1|15.23초, 11개 캡처.|
|X5 표면 신호/사건 전달|2/2|4.82/1.21초, 각각 3/2개 캡처.|
|X6 비행 스트레스|1/1|17.64초, 1,800 프레임. 실제 자연 비행·실플레이 FPS와 별개.|
|X7 기동 프로파일/충돌|2/2|0.62/0.53초. 내비게이션 25,235개, fingerprint `11184170148847383664`; collision fingerprint `2603150473385359096`.|
|CMake 독립 배포 기동 스모크|1/1 (부분)|저장소 밖 임시 배포 폴더의 팩 사용 확인. `startup_ready` 3716.124ms, 10초 관찰 후 정상 종료 코드 0, stderr 0바이트, 강제 종료 없음. `deployment-stdout.log`, `deployment-stderr.log`, `deployment-process.json`. 실제 입력·화면 확인 및 VS 배포 비교는 미실행.|

### 실패 인계

|번호|관련 QA|재현 내용|판정 / 인계|
|---|---|---|---|
|BT-001|A05, V05, X2|`GameplayTests.exe --stage3-verify`, `GameplayTests.cpp:7507`, `g.Surface()->Stream().RoadWallBlocked(*snap, tipPt, 0.5)` assertion 실패, 0xC0000409. 2/2 재현(서로 다른 테스트 프로필). 얕은 지하차도 진입부에서 중앙 노면 통과, 측면 난간 끝 차단을 기대하지만 해당 차단 검사 실패.|자동 검사 실패 확인. 실제 충돌 결함인지 검사 기대값/재현 좌표 문제인지는 개발 담당 정밀 검토 필요. `X2-failure-source-context.txt`, `X2-retry-detailed.log`. X2의 이후 검증은 첫 실패 지점에서 중단되어 통과 처리 불가.|
|BT-002|보조 검사|`tests/ContentQualityChecks.ps1 -Run`: UTF-8 검사 170개 통과 후 39행 `Get-FileHash`가 없는 `tests/RoadPlanTests.cpp` 참조.|보조 스크립트 결함, exit 1. `ContentQualityChecks.log`. CMake 전체 빌드 실패 아님.|
|BT-003|보조 검사|x64 VS Native Tools에서 `tests/WorldStreamingTests.ps1 -Run`: `BuildSurfaceRoadNetwork` LNK2019 및 LNK1120. 별도 스크립트의 소스 목록에 `RuralRoads.cpp`가 없음.|보조 스크립트 결함, exit 1. `WorldStreaming-script.log`, `WorldStreaming-native-build.log`. CMake WorldStreaming은 통과.|

기타 독립 검사는 ResourcePipeline, MonitorCatalog, PerformanceAnalysis, ResourceBuild, ResourceBootstrap 모두 통과(`standalone-results.csv`).

### 성능 기록(자동 렌더 벤치마크)

RTX 5080, 1280×800, 장면 16개, 준비 24프레임, 표본 120프레임. 가장 높은 p99 장면은 두 경로 모두 `planet_surface_security_5stars`.

|경로|해당 장면 평균 ms|p99 ms|전체 장면 최대 ms|기존 benchmark over_budget_frames 합계|
|---|---:|---:|---:|---:|
|WGL|4.987|7.082|9.140|0|
|GLFW|5.045|6.892|9.233|0|

원본 `captures/registered-{WGL,GLFW}/performance.json`, 집계 `render-benchmark.csv`. 실 플레이 목표 144FPS/목표 노트북 60FPS, 장시간 성능, 장면/캡처 육안 품질 판정을 대신하지 않는다.

### 체크리스트 반영 원칙

자동 검사에 해당하는 증거만 기록했다. 수동 조작·화면 비교·분기 전수·실측을 요구하는 66개 체크 행을 일괄 체크하지 않는다. P0 A05/X2 실패는 수정 및 동일 조건 재검증 전까지 열린 상태이며, 보조 스크립트 두 건은 추적한다. 1차 수정본(DEV-001~007)은 별도 회차로 검증한다.

## 후속 부록 — BT-002/003 검사 도구 정적 수정 (2026-12-14)

**기준 회차 결과를 변경하지 않는다. 두 건 모두 소스 수정 완료 / 빌드·실행 재검증 대기.**

|결함|최소 변경|확인 범위|
|---|---|---|
|BT-002|`tests/ContentQualityChecks.ps1`: 삭제된 `RoadPlanTests`를 기본 목록에서 제거. 명시적인 `-Test RoadPlanTests`는 호환 선택자로 남겨 `WorldGenerationTests`, `WorldStreamingTests`, `GameplayTests`로 정규화하며, 기존 중복 제거(`Sort-Object -Unique`) 후 입력 지문·빌드·실행에 사용한다. 기본 대상은 중복 없는 9개이며 `RenderingTests`는 기존처럼 명시 선택이다.|`RuralRoadJunctions`/`Routes`(도로 연결·교차로·경사), `RoadDeckContacts`/`MeshSeamsAndContacts`(도로 접촉·층 분리·청크), `TestConnectedOverworld`/`TestCityQuestAccess`/`TestCityPlanAndSignalProgress`(도시 연결·퀘스트 접근·건물 접근 및 신호) 등 기존 검사 범위를 유지한다. 삭제된 별도 검사의 모든 원래 assertion과 1:1 동일함을 뜻하지 않는다.|
|BT-003|`tests/WorldStreamingTests.ps1`: 독립 CPU 빌드 소스 목록에 `SimpleGame/RuralRoads.cpp` 추가.|`BuildSurfaceRoadNetwork` 정의의 누락 원인을 수정했다. CMake나 게임 코드 변경 없음. 링크 성공 여부는 다음 실행에서 확인한다.|

정적 검증: 두 스크립트 PowerShell AST 구문 오류 0개, UTF-8 BOM/CRLF 유지, `git diff --check` 통과. 기본 검사 소스 9/9, 명시 선택 가능한 실제 검사 소스 10/10, VS 코어 입력 45/45(오브젝트 이름 충돌 0), 독립 스트리밍 CPU 소스 6/6(중복 0), 인코딩 도구·그래픽 프로젝트·런타임 팩·매니페스트 4/4 존재 확인. 호환 선택자에 대응하는 실제 검사 3개는 모두 기본 목록에 포함되며, 겹치는 선택의 정적 목록 대조 결과 고유 대상 3개다.

다음 허가된 회차에서 x64 Native Tools의 `ContentQualityChecks.ps1 -Build -Run` 및 `WorldStreamingTests.ps1 -Run`을 실행해 BT-002/003 종료 여부를 판정한다. 검사 스크립트 자체가 입력 지문에 포함되므로 이전 H3 빌드 기록의 재사용을 피한다. 이번 부록 작성 중에는 스크립트 실행, 컴파일, 게임 실행, 자동 검사 실행을 모두 하지 않았다. BT-001/X2와 DEV-001~007의 판정은 별개다.

## 2차 1차 수정본 빌드 및 우선 회귀 — `712c72f` + 작업 트리 수정(DEV-001~007, BT-002/003, X2 진단)

2026-12-14 12:10~12:13 KST, 별도 로그 `build/qa-round2-20261214/`.

- `cmake --build build/opt-x64 --config Release --parallel 1 -- /nr:false` 성공(exit 0, 62.44초), 경고 C4244 27, C4305 2, C4005 3, D9025 13(단언 활성화). 빌드 전/후 변경 소스 SHA-256 차이 0개(`source-hashes-before-build.csv` / `source-hashes-after-build.csv`, `build-integrity.txt`).
- `GameplayTests.exe` SHA256 `467D69ADC0B97D4A8DF7C8410B20EF8FB0286334AB04DA1EC6BF730FA8235683`, `SimpleGame.exe` `33F6B2609C75065AA04F4092B7E40F2CA894878A3190FA9BDD5642564D93D1B2`; `first-build-bin/`에 해시 일치 사본 보존. 리소스 매니페스트 해시는 기준 회차와 동일하다(`resource-hashes.csv`).
- 각 검사 별 `LOCALAPPDATA`를 `profile-X2`, `profile-story-arc`, `profile-saga`, `profile-X3`에 격리, X3는 고유 새 파일 이용. 모든 인자/시간/바이너리 해시/종료 코드 `.json` 및 stdout/stderr별 로그를 보존했다.

|검사|결과|시간|증거 및 의미|
|---|---|---:|---|
|X2 `--stage3-verify`|실패|20.33초|`X2-stage3-verify.stderr.log`: `tipBlocked` assertion, `GameplayTests.cpp:7612`, 0xC0000409. 기존 BT-001과 동일 조건 재현. 아래 진단을 개발 담당 및 총괄에 인계.|
|`--story-arc`|통과|9.70초|`story-arc.stdout.log`: 1장 본편/후속 장면, DEV-001·005 연관 회귀 통과.|
|`--saga`|통과|11.75초|`saga.stdout.log`: 2~3장, 중립 행성, 4종 결말, 개인 의뢰, 저장/복원, DEV-002~004 연관 회귀 통과.|
|X3 `--checkpoint-write`|통과|3.29초|`checkpoint/fixture.sav` 새 표본; DEV-005 마스크/수량 불일치 저장 거절 및 유효 파일 유지 포함.|
|X3 `--checkpoint-read`|통과|2.44초|새 프로세스에서 동일 fixture 읽기, 비순차 마스크 복원 확인. SHA256 `5C600D4D27FCB54090DC98BCB13D78F3FDC28605501983CFBFDB35AD183540BC`.|

**BT-001 진단**: `frac=0.06`, 선형 fixture 중심 깊이 0.243696m, 중앙 `blocked=0`. 측면 probe의 두 인접 segment가 `inShallowWallBand=1` (측면 거리 7.931901/7.920000m, 내부 반폭 7.6m)이나 실제 지형격자/구간 노면 깊이는 각각 -0.031886/-0.020645m여서 `blocked=0`. 선형 표본과 실제 노면 높이 차이를 확인했다. 시각 난간과 충돌 정합성 및 최소 수정은 개발 담당 판단에 따른다. 아직 BT-001 종료나 A05·V05 통과는 아니다.

이번 지정 회귀 4/5 통과, 전체 CTest/렌더 재실행 및 기본 `Gameplay` 중 DEV-006 검증은 미실행. DEV-007은 컴파일 성공만 확인; 실제 예외 경로 종료코드나 사용자 실플레이를 통과로 간주하지 않는다. BT-002/003 후속 런타임 검증은 별도 기록한다.

## 2차 최종 회귀 부록 — BT-001·VIS-002·G02 수정 반영 (2026-12-14)

**최종 Release 빌드 성공 / 등록 CTest 26/26 / 추가 X1~X7 10/10 / 독립 보조 5/5 / 집중 스토리 2/2. BT-002 독립 네이티브 회귀 11/11, BT-003은 앞선 재실행 통과 및 입력 동일 확인.** 자동 검사 증거이며 수동 플레이·육안 품질·목표 기기 성능 판정을 대체하지 않는다.

- G02 코드 동결 후 16:01:51~16:02:12 KST, `cmake --build build/opt-x64 --config Release --parallel 1 -- /nr:false` exit 0 (21.38초). 경고 C4244 22, C4305 1, D9025 1(테스트 단언 활성화). 소스 입력 245개 빌드 전/후 및 회귀 검사 후 SHA-256 차이 0개, Release 실행 파일 24개 검사 전/후 차이 0개. `build/qa-round2-20261214/final-g02/`에 이 회차 증거 보존.
- 이전 `final/` 회차 X2 19.33초 및 X4 14.53초 통과 기록도 유지. G02 이후에도 동일 검사 재통과했다. 이번 빌드와 검사 중 사용자 실세이브 경로를 사용하지 않았다. 등록 CTest의 Release 원본 정의/인자/제한시간을 복사하고 `LOCALAPPDATA`·캡처 경로를 회차별 신규 경로로 치환했다. 등록 CPU 24개와 X CPU 6개를 단일 CTest `-j 4` 스케줄러에 넣고 동일 `GameplayTests.exe` 검사 8개에 `RESOURCE_LOCK GameplayTestsExe` 적용. 렌더 2+4개는 플레이 담당과 GPU 사용 시간 조율 후 `-j 1` 순차 실행. 체크포인트 쓰기/읽기는 동일 고유 fixture를 CTest fixture 의존성으로 연결했다.
- Release 실행 파일 SHA-256: `GameplayTests.exe` `CB8DBC3E18AF885C93C2300B1CD71B86DF727A0ED760850CD8763C92AD67F287`, `SimpleGame.exe` `4F9C49C97C91C371E7780F3B9EDD558E1DDBC2A3E1AE0B3E9B2F9DE85543E6F6`, `RenderingTests.exe` `CFCA8D49C47377D50A64F932F33BCD8A75B44178C6A0806E31980DF2FE9CCBD5`. 런타임 리소스 매니페스트/팩은 기준 회차와 동일(`artifact-hashes.csv`).
- 원본 증거: `build-meta.txt`, `build-integrity.txt`, `test-integrity.txt`, `CTestTestfile-original.cmake`, `ctest-cpu/CTestTestfile.cmake`, `ctest-gpu/CTestTestfile.cmake`, CTest 상세 로그/XML 및 `all-ctest-results.csv`. 캡처 262 BMP + 6 JSON의 파일별 SHA-256·바이트 수 `capture-inventory.csv`. 이전 회차 로그와 캡처를 덮어쓰지 않았다.

|검사|결과|시간 및 증거|
|---|---:|---|
|등록 CPU CTest 24개|24/24|CPU 스케줄러 전체 30/30, 216.63초. 기본 Gameplay 162.92초(G02 `TestMapOpeningStopsFootMotion` 포함), WorldGeneration 131.13초(69,452 checks), FieldQuality 7.63초, MineQuality 6.57초, StoryFollowups 0.53초.|
|RenderingWGL / RenderingGLFW|2/2|41.75 / 41.21초. GPU 스케줄러 전체 6/6, 125.86초.|
|X1 도시 절차 생성|1/1|5.14초.|
|X2 Stage3Verify|1/1|23.67초, 지하도/고가도로 물리, 야외 Act2-3, 안내 우선순위 및 상실 구역 통과. BT-001 자동 회귀 해결 확인.|
|X3 체크포인트 쓰기/읽기|2/2|7.12 / 2.94초, 별도 프로세스. `checkpoint/fixture.sav` SHA-256 `5C600D4D27FCB54090DC98BCB13D78F3FDC28605501983CFBFDB35AD183540BC`.|
|X4 Stage3 렌더|1/1|16.85초, `captures/stage3/` 11 BMP. VIS-002 관련 자동 렌더 재검증 통과.|
|X5 표면 신호/전달|2/2|5.64 / 1.40초, 각각 3 / 2 BMP.|
|X6 고속 비행 스트레스|1/1|18.89초, 1,800 프레임.|
|X7 시작 프로파일/충돌|2/2|0.56 / 0.46초, navigation fingerprint `11184170148847383664`, collision fingerprint `2603150473385359096`.|
|ResourcePipeline / MonitorCatalog / PerformanceAnalysis / ResourceBuild / ResourceBootstrap|5/5|1.15 / 0.12 / 0.86 / 8.54 / 5.56초. 각각 별도 프로필, `standalone/results.csv` 및 개별 로그.|
|`--story-arc` / `--saga`|2/2|12.30 / 15.12초, 최신 GameplayTests 실행 파일, 개별 프로필. 1장 Act2-4/후일담, 2~3장/중립 행성/4종 결말/개인 의뢰/저장 복원 통과.|

### BT-002 / BT-003 재검증

|결함|결과|증거와 범위|
|---|---|---|
|BT-002|**통과**|첫 시도 x64 Native Tools + Windows PowerShell 5.1에서 UTF-8 170개 통과 후 `Get-FileHash` 명령 미인식(exit 1, 3.10초). 환경 진단에서 PSModulePath 내 PowerShell 7 모듈 경로 우선 상태 확인. 원본 스크립트 변경 없이 x64 Native Tools + PowerShell 7.7 + `CL=/MP4`로 `ContentQualityChecks.ps1 -Build -Run` 별도 재시도: 16:03:14~16:08:51, exit 0, 336.95초. 단언 활성화/최적화 네이티브 코어 및 기본 9개 실행 파일 새 빌드, 런타임 9/9와 체크포인트 쓰기/읽기 2/2. 지문 `EC21755D31D6A05C5FE7D7376FB4C9EABF7297FCE5C46D7B1A1B504835D409D2`, `final-g02/BT-002/retry-pwsh/results.json`, 빌드/테스트 개별 로그 및 실행 파일 해시 보존. 스크립트 자체 격리 저장 경로 `x64/H3Checks/UserData`. 기존 삭제된 RoadPlanTests 관련 실패 해소 확인.|
|BT-003|**통과(앞선 실행)**|이전 `final/BT-003/` 12:17:47~12:18:00 KST x64 Native Tools `WorldStreamingTests.ps1 -Run` exit 0, 12.90초, 138,154 checks. 최종 G02 회차에서 해당 독립 스크립트 성공 당시 입력 13개 SHA-256과 현재 입력 13개 일치(`final-g02/BT003-input-integrity.txt`, `BT003-current-input-hashes.csv`), 독립 스크립트 자체는 중복 실행하지 않았다. 최신 CTest와 BT-002 내 WorldStreamingTests도 실행 통과(후자 138,154 checks).|

### 렌더 표본 보충 — 병행 부하 없는 전용 benchmark

등록 렌더는 CPU 테스트와 BT-002를 병행했으므로 해당 수치만으로 성능 결론을 내리지 않는다. 모든 자동 검사·추가 스크립트 및 플레이 렌더 작업 종료 확인 후 같은 Release 해시의 `RenderingTests.exe --benchmark <고유 출력 경로> [--glfw]`를 16:09:19~16:09:44에 각 1회 순차 실행(각각 exit 0, WGL 12.36초/GLFW 12.68초; RTX 5080, 1280×800, 16장면, 준비 24/표본 120프레임). 알려진 QA 병행 부하는 없는 상태였으나 시스템 전체 백그라운드 부하를 통제한 장시간 실플레이 시험은 아니다.

|경로|planet_surface_security_5stars 평균 ms|p95 ms|p99 ms|최대 ms|16.67ms 초과 프레임|
|---|---:|---:|---:|---:|---:|
|WGL|5.925|7.573|7.883|10.349|0/120|
|GLFW|6.057|7.811|8.504|11.392|0/120|

원본 `isolated-benchmark/{WGL,GLFW}/performance.json`, 개별 `run-meta.txt`·`benchmark.log`, `performance-hashes.csv`. 해당 장면 양쪽 p95 6.94ms 기준 초과가 별도 실행에서도 재현되므로 자동 렌더 통과를 144FPS 목표 충족으로 해석하지 않는다. 목표 노트북, 장시간 실제 플레이 FPS, 시각 품질은 별도로 판단한다.

## 3차 우선 회귀 부록 — 월드 상호작용 UI 및 단서 진행 표시 (2026-12-14)

### 3차 1차 수정본: 자동 검사 8/8, 동일 입력 재생 1/1

- 시작 HEAD `d7251f12023974cec8d96bcb17bc10c4d510c554` + 미커밋 소스 수정본(Drawing.cpp/.h, Renderer.cpp, Scene.cpp, WorldEncounters.cpp, 신규 WorldPromptLayout.h). 21:15:32~21:16:26 KST, `cmake --build build/opt-x64 --config Release --parallel 1 -- /nr:false`: exit 0, 54.46초. 경고 C4244 26, C4305 2, C4005 2, D9025 4(assertion 활성화). 신규 헤더 포함 입력 255개 SHA-256 전후 차이 0개. 리소스 manifest/pack 해시는 2차와 동일.
- 증거: `build/qa-round3/`의 `build-meta.txt`, `build-integrity.txt`, `source-hashes-before-build.csv` / `source-hashes-after-build.csv`, `executable-hashes.csv`, `artifact-hashes.csv`. 검증 대상 바이너리 6개를 `tested-binaries/`에 별도로 복사해 해시 일치 확인(`tested-binary-copy-integrity.txt`).
- 1차 수정본 GameCore.lib SHA256 `301918DF62FDC67B6F66CACE23F04E2C8E9B02EF67B7218A7F2B93B056354504`, GameplayTests.exe `ABFCCEC65175EDB5EF96410C3B3CD5494B4C56B63B3EE6F7A3C2EB8920A1CBE2`, RenderingTests.exe `5AA6660EB17A79D6D9E87C3EAFA905EB6EEC92628C7838A0D70A16FC28E6E21C`, SimpleGame.exe `63E73341394153AA408D235E37F3471EF08D60A15740DA43BAD0A74D5CC679BD`.
- CTest 원본 정의의 실행 파일/작업 경로/제한시간을 유지하고 LOCALAPPDATA와 출력 경로를 해당 QA 디렉터리에 격리. CPU 5종은 `-j 2`(동일 GameplayTests.exe 테스트 간 RESOURCE_LOCK), GPU 3종은 `-j 1`. 각각 `ctest-cpu-extended.log/.xml`, `ctest-gpu.log/.xml`, `*-detailed.log`, `*-meta.txt`. CPU 157.91초, GPU 97.13초, exit 0/0. 성능 평가는 이 회귀에 포함하지 않는다.

|검사|결과|시간(초)|
|---|---|---:|
|MapHud|통과|0.63|
|RenderQueueSmoke|통과|0.47|
|Gameplay|통과|146.58|
|FieldQuality|통과|5.96|
|MineQuality|통과|5.37|
|RenderingWGL|통과|43.45|
|RenderingGLFW|통과|39.17|
|X4 Stage3Render|통과|14.50|

GPU 캡처는 WGL/GLFW 각각 123 BMP + 3 JSON, X4 11 BMP. 이 자동 통과는 플레이의 모든 UX/시각 품질 확인과 동일하지 않다.

**입력 재생:** 이전 QA 드라이버 소스 그대로 새 GameCore.lib에 링크(링크 전후 라이브러리 해시 일치). 새 게임, 숨김 GLFW 창 1280×800, 고정 1/60초 입력/업데이트, 강제 스테이지·위치 조작 없이 `build/qa-event3/commands.txt`의 clue2-interact까지 재생(2차 G02 입력 prefix 동일), 분리된 LOCALAPPDATA 사용. 21:16:42~21:17:09 KST, exit 0, 27.29초 실시간, 시뮬레이션 125.13초(7,508프레임), BMP 32장, GL 오류 0, stderr 0 byte. 수정 전 3차 같은 32개 MARK와 프레임/플레이시간/좌표/속도/모드 수치 동일, 차이 0(`replay-state-integrity.txt`). 명령 입력 SHA256 `9D8394D649A20BC97A5E707AB7629FAC457B27DD9D1F18189CB9BFFC34CA83B6`.

|동일 입력 캡처|시각 비교 결과|
|---|---|
|encounter-contact|기존 겹쳤던 익명 제보자 이름과 상호작용 pill 분리, E 표기 확인.|
|encounter-accepted|기존 하단 우측 무기 HUD에 가려진 pill 이동, '발주 암호 단서 확보' 번호 제거, 진행 0/2 표시 유지.|
|clue2-interact|기존 '발주 암호 단서 확보 (2/2) 완료 (1/2)'의 모순 제거, '발주 암호 단서 확보 완료 (1/2)' 및 HUD 1/2 확인. 다만 상단 우측 미니맵이 다른 단서 pill 일부를 가리고, 상단 좌측 목표 HUD와 NPC 이름이 겹치는 기존 문제는 남아 상단 예약 영역 보완 대상으로 인계. |

캡처 원본 `build/qa-round3/explore-free/captures/{encounter-contact,encounter-accepted,clue2-interact}.bmp`, 비교용 PNG `explore-free/{tag}.png` 및 `explore-free/{tag}-before.png`. 해시 `explore-free/capture-hashes.csv`; 1차 증거는 후속 빌드에서 덮어쓰지 않는다.

### 3차 최종 수정본: 상단 HUD 겹침 보완 후 지정 회귀 3/3, 동일 입력 재생 1/1

- 21:19:36~21:19:49 KST, 전체 Release x64 재빌드 exit 0, 13.49초. 빌드 중 새 경고 없음. 첫 동결 빌드와 비교한 입력 변경은 WorldPromptLayout.h 한 개(상단 HUD 예약 및 배치 탐색 보완). 최종 빌드 / 테스트 전후 소스 입력 255개 및 Release EXE 해시 변화 0개. 근거 `build/qa-round3-final-ui/{build-integrity,test-integrity}.txt`, `source-hashes-*.csv`, `executable-hashes*.csv`, `artifact-hashes.csv`. 첫 검사 8건은 첫 바이너리에 대한 결과로 구분하며 최종 수정본에서 재실행하지 않은 5건을 최종 바이너리 통과로 주장하지 않는다.
- 최종 GameCore.lib SHA256 `CEC2A1CF11B1245331EA83E90FEFB0EB85F1B72A534AA684068C23B45E8DA93F`, SimpleGame.exe `E0216D87823156FD187D19F69CCCBC250ACAC330080F9549E9B9A4A35035D941`, RenderingTests.exe `0C4EF02C9A3AD9C067AE5F0E75BF6DFD296F020B67AE4BDD6BC01C5686912543`, MapHudTests.exe `BA07AC338B5A67CFA797B021F3AA6A2C4D5D0D5334978F4DE59ED7F2D447286C`.
- 새 QA 폴더의 CTest 정의와 LOCALAPPDATA로 각각 실행. CPU/GPU exit 0/0; `ctest-cpu.log/.xml`, `ctest-gpu.log/.xml` 및 상세·메타 로그. GLFW 123 BMP + 3 JSON, X4 11 BMP. 성능 평가는 제외.

|최종 수정본 지정 검사|결과|시간(초)|
|---|---|---:|
|MapHud|통과|0.54|
|RenderingGLFW|통과|34.73|
|X4 Stage3Render|통과|14.21|

**최종 입력 재생:** 새 GameCore.lib에 별도 재링크한 동일 드라이버 및 동일 SHA-256 입력 파일로 재생(별도 프로필). 21:20:01~21:20:27 KST, exit 0, 26.16초, 7,508프레임(125.13초 시뮬레이션), 32 BMP, GL 오류 0, stderr 0 byte. 수정 전 qa-event3의 동일 32개 MARK 수치 모두 차이 0(`replay-state-integrity.txt`).

|최종 캡처|직접 비교 확인|
|---|---|
|encounter-contact|익명 제보자 이름과 상호작용 pill이 구분되며 E 표시가 유지된다.|
|encounter-accepted|단서 이름 pill과 하단 무기 HUD가 분리되고 번호 오해가 사라진다. HUD 0/2 유지.|
|clue2-interact|익명 제보자 이름이 상단 목표 HUD 오른쪽으로 이동하여 가려지지 않고, '밀수 화물 적하 목록 확보' pill을 미니맵 위에서 E까지 읽을 수 있다. 완료 표시는 HUD 1/2와 '발주 암호 단서 확보 완료 (1/2)'로 일치한다.|

최종 증거 `build/qa-round3-final-ui/explore-free/captures/` 32 BMP 및 대표 3장 PNG(`explore-free/{encounter-contact,encounter-accepted,clue2-interact}.png`), `explore-free/capture-hashes.csv`와 `capture-inventory.csv`. 동일 위치/상황 재생 및 1280×800 대표 3개 캡처 범위의 개선을 직접 검증했으며, 모든 화면 비율·고밀도 프롬프트·상태별 HUD의 완전한 시각 검증은 아니다. 전체 회귀는 1차 8/8 및 후속 3/3, 입력 재생 각각 1/1이다.
