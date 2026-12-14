# 기존 테스트 범위와 누락 분석

상단의 변경표는 12월 14일 작업 트리를 반영한다. 아래 §1~5의 파일 행 번호와 누락 목록은 수정 전 커밋 기준이다. 검사별 실행 결과와 바이너리 식별자는 [빌드·자동 검사 기록](QA_BUILD_TEST_RESULTS.md)에서 확인한다.

[총괄 보고서](QA_OVERVIEW.md) · [검사 ID와 판정 기준](QA_CHECKLIST.md) · 2026-12-14 · `iss06_QA / 712c72f`

## 3차 · 광산과 밀수 사건의 판정 기준

|검사|기존 검사에서 생략한 행동|3차 비교 기준|
|---|---|---|
|S02·G14~G17 광산|[GameplayTests.cpp](../tests/GameplayTests.cpp)의 광산 귀환 검사는 입구와 리아 위치로 플레이어를 직접 옮긴다.|하강 지점 → 리아 → 실제 광산 진입 → 현장 보고까지 도달한 마지막 단계를 기록한다. 동행한 리아에게 보고할 수 있는 상태에서 헤일로 복귀를 요구하는지 대조한다.|
|G12·G18·G22·G23 밀수|같은 파일의 `SmugglerStandoff` 검사는 이전 월드의 제보자·단서·조직장 위치를 직접 지정하고 협상 후 고철이 5개 이상 늘었는지 확인한다.|실제 지표에서 두 단서를 각각 조사한 뒤 선택한다. 선택 직전과 완료 직후의 자원, 재방문 후 추가 지급 여부를 구분한다.|
|V07·V10 겹침|렌더링 성공과 이미지 생성만으로는 글자 겹침이 드러나지 않는다.|도시의 마라·주민 표식, 사건의 제보자 이름·상호작용, 하단 단서와 고정 HUD를 같은 장면에서 전후 대조한다. 화면 밖 대상의 숨김과 화면 안 문구의 잘림을 분리한다.|

[WorldEncounters.cpp](../SimpleGame/WorldEncounters.cpp)의 `GrantReward` 기준으로 협상은 185 Cr·110 XP·고철 5·회복 키트 1, 정보 거래는 350 Cr·95 XP·고철 4·키트 0이다. 이는 상한 적용 전 지급 예정량이다. 완료 안내에는 키트가 표시되지 않으므로 키트 지급은 소지량으로 확인한다. 완료 직후의 보상과 저장 후 재방문 결과도 별도 판정한다.

## 2차에 추가된 검사와 남은 공백

|검사|추가된 검증|이 증거로 확인할 수 없는 것|
|---|---|---|
|Gameplay, `--story-arc`, `--saga`|S44·62·74·82·83의 대화 시작 시점, 취소, 다시 시작, 완료 시점의 플래그와 구역을 대조한다. 대화 큐와 중단 후 비차단 모드 복원도 확인한다.|S13의 실제 선택창 8조합, 모든 구역 이동과 자동 저장 시점, 결말 ③·④의 기획 의도|
|작전 설비와 X3|게임 내 비순차 작동과 중복 방지는 본편에서 검사한다. X3에서는 세 설비의 비순차 비트 조합을 직접 만들고, 수량이 어긋난 저장을 거부한 뒤 정상 파일을 다른 프로세스에서 읽는다.|이전 배치의 실제 저장본 및 손상 파일·백업 조합 전수, 정상 조작으로 모든 순열 완주|
|X2|실제 난간 끝의 기존 실패 좌표를 유지했다. 반대편과 별도의 도로 표본에서 중앙 통행, 얕은 측벽과 상부 등 차단 경계를 검증한다.|이동 중 시야·가림, 양방향 차량 주행과 탑승 전후의 접촉|
|BT-002·003|기존 `RoadPlanTests` 선택은 월드 생성·스트리밍·게임플레이 3개로 연결된다. 스트리밍 단독 빌드에는 `RuralRoads.cpp`가 추가됐다.|삭제된 검사의 모든 검증문이 그대로 유지됐는지 여부|
|G02 입력|두 지도 입력 경로에서 보행 정지·M 반복·회피 취소·탑승 상태를 검사하는 `TestMapOpeningStopsFootMotion`을 추가했다. 별도 60Hz 입력 재현에서 지도 복귀 이동이 0.306m에서 0m로 줄었다.|OS 포커스 전환, 장비창, 실제 키보드에서의 반복 입력과 장시간 운전|
|V07 표식|X4 수로의 우측 표식과 E 키를 전후 비교한다. 두 그래픽 백엔드의 BMP를 파일명·해상도별로 맞춰 RGB 절대 차이를 구한다.|두 백엔드에 공통인 잘림·겹침, 다양한 DPI와 연속 카메라 전환|

**화면 비교 결과**. 장면별 평균은 한 장의 모든 픽셀과 RGB 세 채널에 대한 절대 차이의 평균(0~255)이다. 알파와 메타데이터를 포함한 파일 해시 일치율과 구분한다. 원본 수치는 `build/qa-round2-20261214/`의 CSV에 있다.

|비교 조합|같은 파일명과 크기|RGB 완전 일치|장면별 평균 차이 최댓값|집계 파일|
|---|---:|---:|---:|---|
|기준 WGL ↔ GLFW|123쌍|71쌍|0.00823|baseline-visual.csv|
|최종 WGL ↔ GLFW|123쌍|73쌍|0.01738|final-visual.csv|
|WGL 수정 전 ↔ 최종|123쌍|36쌍|1.56994|wgl-before-after.csv|
|GLFW 수정 전 ↔ 최종|123쌍|33쌍|1.56359|glfw-before-after.csv|
|X4 기준 ↔ 난간·표식 수정|11쌍|6쌍|1.70398|stage3-diff.csv|
|X4 난간·표식 수정 ↔ 지도 수정 반영|11쌍|11쌍|0|stage3-g02-diff.csv|

가장 차이가 큰 WGL 수정 전후 표본 `feat-zoom-max.bmp`에서는 화면 밖에 중심이 있는 안내판의 잘린 윗부분이 사라졌다. `city-640.bmp` 하단의 ‘마라 / 선택 의뢰’와 ‘헤일로 / 주민 20명’은 두 버전 모두 겹쳤다. 서로 다른 백엔드에서 화면이 일치해도 같은 표시 문제가 남을 수 있다.

**최종 실행 범위**. 기준 검사 이름과 최신 JUnit 두 파일을 대조했다. 26개 등록 검사와 10개 추가 실행이 각각 한 번씩 기록됐고 실패·건너뜀은 없다. 이전에 실패한 X2도 23.67초에 통과했다. X3 쓰기·읽기, X5 두 장면, X7 두 모드는 각각 두 번으로 센다. 이전 실패 재현용 X2 재시도와 별도 스토리 재실행은 분모에서 제외했다.

## 기준 커밋의 검사 구성

[테스트 디렉터리](../tests)에는 C++ 22개, PowerShell 5개, Node 2개가 있다. [CMakeLists.txt](../CMakeLists.txt) 88~133에서 일반 21개 + Gameplay 인자별 3개 + 렌더 백엔드 2개로 **CTest 26개**를 등록한다. MSVC 테스트 타깃은 `/UNDEBUG`를 쓴다. 이 수치는 등록 단위이며 코드 커버리지나 성공률이 아니다.

## 1. 기존 결과의 적용 범위

다음 경로는 작업 PC의 로컬 로그다. 날짜가 다른 부분 실행은 합산하지 않는다.

|근거|로그에서 읽은 결과|해석|
|---|---|---|
|`build/qa-fixes-20261209/final-ctest.log`와 같은 폴더의 `gameplay-ctest.log`|25개 중 24개 통과, Gameplay의 Dialogue::Select 검증 실패. 이후 Gameplay 단독 1개 통과.|당시 MonitorServer 제외. 통합 문서 382행은 거래 전 치안 상태 복구를 기록한다. 초기 실패를 현재 결함으로 재분류하지 않는다.|
|`build/qa-stage3-20261210/ctest-verified.log`|Gameplay, PlayerMobility, Civic, MapHud, WorldGeneration, WorldStreaming, RenderingGLFW 7개 통과.|파일명에 stage3가 있어도 X2 호출 근거는 없다.|
|`build/qa-character-20261210/ctest-final.log`|RenderingWGL/GLFW, ResourceLoading, RenderQueueSmoke, ResourceAssets 5개 통과.|당시 두 렌더 백엔드 검사 기록이다. 현재 옷장 전환의 육안 통과 근거는 없다.|
|`build/opt-x64/Testing/Temporary/LastTest.log`|12월 14일 01시 57분 시작. ResourceLoading, ResourceAssets, RenderQueueSmoke, WorldGeneration 4개 각각 Test Passed.|같은 이름이 남은 LastTestsFailed.log보다 이 결과 파일의 수정 시각이 늦다. 현재 HEAD 및 전체 26개의 결과는 확정할 수 없다.|

## 2. CTest 등록 항목 전수 대조

기본 파일명은 `tests/<등록명>Tests.cpp`다. 인자나 파일이 다른 경우 아래에 표기했다. 오른쪽 열은 기존 검사만으로 판정할 수 없는 항목이다.

|등록명|직접 확인하는 범위|남는 확인 · 체크 ID|
|---|---|---|
|Gameplay|[기본 호출부](../tests/GameplayTests.cpp) 7955~8047. 이동·거래·시설·저장·지역·동료·사건·1부·후반 사가를 한 프로세스에서 검사한다.|정상 입력으로 새 게임부터 결말까지 연결, 순서 의존성, 별도 X1·X2. G04~G13·S01~S14|
|FieldQuality|GameplayTests `--field-quality` 6927~6990. 둥지 개별 노드 복원, 드론과 생물 사건.|19종 전 분기의 1회 보상과 실패 복귀. G12|
|MineQuality|GameplayTests `--mine-quality` 6991~7145. 광산 성장, 수호체 패턴·보상과 재등장 제한.|실제 조작으로 이탈·보고·재입장과 안내 연결. S02|
|StoryFollowups|GameplayTests `--story-followups` 7955~7965. 대화 문맥, 후속 선택, 기록, 귀환을 별도 실행한다.|후반 장면의 선확정, 대사 중단, 채널별 결말. S06·S08·S10~S14|
|PlayerCombat|공통 행동 규칙과 입력 연결, 한도 도달 시 처리.|층이 다른 대상과 HUD 상태. A05·G03|
|PlayerMobility|회피·스태미너·상태별 입력·포즈 인계·저장.|저프레임, 지도·포커스 전환 동시 입력. G02·G03|
|Movement|출발·제동·반전·30/60/144Hz·도시/광산·바이크 관성.|경사로 실제 발·바퀴 접지와 카메라 체감. A10·V04|
|NpcPerception|시야 경계, 역할별 판단과 기억.|다층 차폐와 장기 이탈. A09|
|NpcCooperation|경고 대상·거리·만료·재전파 제한.|여러 집단과 경계 인계. A09|
|NpcSupport|지원 시간, 중단·재시작, 비정상 시간값.|지원 중 승차·시설 전환·의료 이송. G10|
|SecurityResponse|열기·시간 임계, 5단계, 성장 상한과 비정상 수치.|사건 귀속과 실제 HUD·투항 결과. G06|
|Civic|치안·추적·사고·잔해·경로·의료 이송·피해 귀속.|장거리 인계, 거래 상태 잔류와 탑승 실패. G04~G06|
|MapHud|회전 투영, 목적지·입력, 레터박스와 HUD 구역 분리.|긴 한글, 극점 드래그, 소실 영역 클리핑. V07~V09|
|SceneGraph|계층, 순서, 수명과 변하지 않은 배치 재사용.|실제 월드 전환 중 잔상과 누락. V03·P05|
|ConsoleOutput|UTF-8 콘솔, 고정 진단 영역·페이지·리디렉션.|배포본 장시간 로그 보존과 종료 오류. P07|
|World|행성 식별, 구면 좌표 왕복·일주, 큐브 경계와 지도 좌표.|장시간 화면 떨림, 동료 인계. A01|
|WorldGeneration|도로 교차·병합, 시드 재현, 중계환, 행성 프로필, 도시 신호.|실제 차량이 지나갈 수 있는 합류부·미접속 끝점. A03·A04|
|WorldStreaming|노면과 청크 경계, 큐 취소·행성 변경·고장·종료, 원점 이동.|실제 GPU 게시 지연·비행 착륙 직후 화면. A02·P04|
|ResourceAssets|리그·소켓·조립·헤어 ID·NPC 외형 재현. 360~411행은 플레이어/주민 선택을 구분한다.|옷장 저장 후 동일 외형, 목·귀·헬멧 간섭. V02·V03|
|ResourceLoading|23본 캐릭터 클립, 실제 행렬 변화와 공유 저장소.|별도 배포 폴더의 팩 외부 이미지 누락. V01|
|RenderQueueSmoke|작은 오프스크린 화면의 픽셀·합성·배칭·인스턴싱 및 GL 오류.|실제 군중 장면의 GPU 경로와 비용. P03|
|MonitorServer|로컬 상태·모델 API, 카탈로그 요청·교체·중단, 재시작.|브라우저 표시와 실플레이 비용. P06|
|Startup|CPU 자원 준비, 도로·월드, private bytes와 내비게이션 식별값 출력.|시간 상한 자동 실패 조건이 없다. 타이틀·첫 입력은 별도 측정한다. G01·P01|
|GlfwPlatform|아틀라스 메타데이터, 키·커서·DPI 변환, 폰트·창·포커스·종료.|서로 다른 DPI의 모니터 전환과 전체 화면. V07·G02|
|RenderingWGL|RenderingTests의 기본 WGL 경로. 모델·애니메이션·깊이·그림자·PBR·픽셀 검사와 장면 캡처, BenchmarkQuality 측정.|미세한 관통과 텍스트 잘림은 별도 판독. V01~V10|
|RenderingGLFW|같은 실행 파일의 `--glfw` 경로로 컨텍스트를 바꾼다.|두 출력 이미지의 의미적 일치와 실제 장시간 프레임은 별도 검증. V01~V10·P02|

## 3. 별도 검사와 기본 실행의 중복 범위

[GameplayTests.cpp](../tests/GameplayTests.cpp)의 인자 없는 `void Test…()` 정의 66개와 기본 경로의 직접 호출 64개를 대조했다. 차집합은 X1·X2다. `--story-arc`, `--saga`, `--encounters`, `--checkpoint-compat`, `--aircraft`, `--residence` 등은 이미 기본 경로에서 호출하는 함수를 따로 돌리는 옵션이다. FieldQuality, MineQuality, StoryFollowups도 기본 호출과 중복된다. **X3은 별도 프로세스 간 쓰기·읽기**라는 차이가 있다.

아래는 실행 담당자용 인자표다. 별도 실행은 저장소 루트에서 테스트용 LOCALAPPDATA와 새 출력 경로를 사용한다. 파일명과 출력 폴더는 검사별로 분리한다. 렌더 전용 인자는 [RenderingTests.cpp](../tests/RenderingTests.cpp) 3585~3823 기준이며 GLFW 사용 시 마지막에 `--glfw`를 둔다.

|구분|실행 파일과 인자|추가 근거와 한계|
|---|---|---|
|X1|GameplayTests.exe `--procedural-city`|1192~1313. 헤일로 진입부·주민 42명·순찰·선회와 차량 방향을 검사한다.|
|X2|GameplayTests.exe `--stage3-verify`|7146~7602. 고가·지하·램프, 야외 작전, 소실 동기화, 구체 극점 회전, 수로와 다리. 기본 Gameplay와 별도다.|
|X3|GameplayTests.exe `--checkpoint-write <새 파일>` 종료 후 새 프로세스로 `--checkpoint-read <같은 파일>`|7941~7954. 알려진 상태의 프로세스 간 복원이다. 구버전 실세이브 호환이나 S05의 임의 장치 순서는 별도 표본이 필요하다.|
|X4|RenderingTests.exe `--stage3-render <폴더>`|고가 합류·지하 진입·수로·소실·극점·관문 캡처. 캡처 함수 일부는 구조물 발견 조건이 있으므로 생성 파일 목록과 화면을 확인한다.|
|X5|RenderingTests.exe `--surface-signals <폴더>`, `--encounter-delivery <다른 폴더>`를 각각 실행|실제 지표 신호와 사건 애니메이션·효과·광산 HUD를 검사한다. 19종 완주 증거와는 구분한다.|
|X6|RenderingTests.exe `--flight-stress`. 측정만 다시 할 때 `--benchmark <폴더>`|기본 두 렌더 검사도 3824행에서 BenchmarkQuality를 호출한다. performance.json은 1280×800, 16장면, 준비 24프레임·표본 120프레임이다. 별도 비행은 1,800프레임 동안 체력을 매 프레임 복원하고 주기적으로 위치를 옮긴다. 연속 자연 비행·피해·목표 FPS는 별도다.|
|X7|StartupTests.exe `--profile`, `--collision`을 각각 실행|추가 프로파일과 충돌 식별값을 수집한다. 같은 빌드 조건의 기준값과 비교한다.|

**실행 결과 판독 시 주의할 점**

- CTest는 소스 루트를 작업 디렉터리로 지정하며 등록명별 LOCALAPPDATA를 설정한다. 일부 검사는 `x64/RevisionChecks`도 사용한다. 독립 배포 누락은 G01/V01에서 잡는다.
- [SimpleGame.cpp](../SimpleGame/SimpleGame.cpp) 106~117에서 실행 루프 예외를 stderr에 남긴 뒤 종료 코드 0으로 끝날 수 있다. G01/P07은 종료 코드와 오류 로그를 함께 본다.
- [RenderQueueSmokeTests.cpp](../tests/RenderQueueSmokeTests.cpp) 39~43에서 OpenGL 3.0 미지원 시 77을 반환한다. 현재 CMake에 해당 코드의 건너뛰기 설정이 없다. 환경 미지원과 렌더링 검증 실패를 구분한다.

## 4. CTest 밖의 검사 스크립트 7개

|파일|검사 목적|현재 제약|
|---|---|---|
|[ContentQualityChecks.ps1](../tests/ContentQualityChecks.ps1)|별도 빌드·실행, 입력 해시·시간 제한, Gameplay 이후 X3.|4~5행의 기본 목록에 현재 없는 `tests/RoadPlanTests.cpp`가 있다. 36~39행의 입력 해시 단계부터 실패할 가능성이 있다.|
|[WorldStreamingTests.ps1](../tests/WorldStreamingTests.ps1)|독립 CPU 지형 검사 빌드 및 선택 실행.|소스 목록에 RuralRoads.cpp가 없다. WorldGeneration.cpp 1723에서 부르는 BuildSurfaceRoadNetwork 정의는 RuralRoads.cpp 354에 있다. 링크 실패 예상이며 실제 빌드 판정은 보류한다.|
|[PerformanceAnalysisTests.ps1](../tests/PerformanceAnalysisTests.ps1)|합성 로그로 통계·대상 판정 확인.|실제 장비 성능 검사가 아니다. [분석기](../tools/Measure-GamePerformance.ps1) 4, 103~109의 GPU 기본값과 60 FPS 기준을 확인한다.|
|[ResourceBootstrapTests.ps1](../tests/ResourceBootstrapTests.ps1)|Node 경로·명시적 실행 파일·누락 런타임 처리.|배포 폴더의 실제 그래픽은 확인하지 않는다.|
|[ResourceBuildTests.ps1](../tests/ResourceBuildTests.ps1)|MSBuild의 무변경 생략, 변경·삭제·이름 변경·강제 준비.|모의 변환을 쓰므로 실제 팩 품질·CMake 배포와 구분한다.|
|[ResourcePipelineTests.mjs](../tests/ResourcePipelineTests.mjs)|누락·오래된·손상 캐시 감지.|정상 파일 안의 잘못된 외형이나 재질 배치는 별도다.|
|[MonitorCatalogTests.mjs](../tests/MonitorCatalogTests.mjs)|모델 목록 대기, 직렬화 오류, 연결 실패·재접속 처리.|브라우저 전체와 게임을 동시에 가동한 실측은 별도다.|

보조 경로의 두 문제는 정적 대조 결과다. CMake는 별도 목록으로 RuralRoads.cpp를 포함하므로 두 스크립트 문제를 게임 전체 빌드 실패로 확대하지 않는다.

## 5. 정밀 검사 담당에게 넘길 우선 누락

|우선|빠진 검증|실제 테스트에서 본 제약|인계|
|---|---|---|---|
|P0|후반 대사 완료 전후의 상태|GameplayTests.cpp 6322~6324는 S36 대사를 끝낸 뒤에만 확인한다. S62도 7706~7710에서 E 차단과 F 성공 후 결과를 본다.|S06·S08·S10·S11. 시작 실패·중단·재개 시 상태를 각각 대조한다.|
|P0|선행 조건 미충족 시 차단과 결말 UI|7693행은 테스트 스테이지에서 시작한다. 7744행은 KeepEcho, 7756행은 세이라 경유, 7810~7840행은 같은 상태에서 네 결말 함수를 직접 호출하고 마지막 결말을 저장·복원한다.|S09·S12~S14. 미해금 방문, 오르엔 경유, 실제 선택창과 각 결말 독립 세이브를 추가한다.|
|P0|순서가 다른 설비의 영속성|6246~6253행은 보조 전원 1번을 먼저 켜고 구역을 다시 만든다. 표식 0→1, 차단 장치 0→1→2 순서는 비순차 저장을 보장하지 않는다.|S05·A07. 세 마스크를 각각 비순차 처리하고 프로세스와 행성을 바꾼다.|
|P0|실제 배포와 공간 일치|소스 루트 검사와 X2의 정적 좌표 검사만으로 이동 중 메시·물리·카메라를 함께 확인할 수 없다.|G01·V01·A05·A06·A11. 실제 경로 연속 영상과 접촉 좌표를 남긴다.|
|P1|미니게임 조작과 사건 완주|6633~6638행은 19종 출현을 확인한다. 6679~6742행에서 회로와 신호는 CompleteForTest, 문양은 Tab, 채취는 HarvestResourceNode 직접 호출을 쓴다.|G11·G12. 실제 입력·실패·취소·우회 및 단계별 보상 검증을 분리한다.|
|P1|퀘스트·미션의 체감 품질|직접 이동이나 대화를 생략하는 테스트 경로는 목표 이해도, 불필요한 왕복, 반복 피로와 재도전 경험을 측정하지 않는다.|G14~G18. 공략 없이 진행한 장면 영상과 구간별 시간, 선택 결과를 수집한다.|
|P1|랜덤 이벤트의 체감 품질|유형 생성 및 개별 사건 성공 검사는 실제 주행 중 노출 간격, 현장 맥락, 무시·이탈 시 불편을 판정하지 않는다.|G19~G23. 노선과 이동수단을 맞추고 발견·개입·재방문 기록을 비교한다.|
|P1|검사 대상 GPU, 장시간 안정성과 화면 품질|벤치마크의 짧은 고정 장면, 합성 로그, 이미지 생성은 서로 다른 증거다.|P01~P07·V02~V10. 실제 기기 성능, 연속 플레이, 사람이 확인한 캡처를 각각 기록한다.|
