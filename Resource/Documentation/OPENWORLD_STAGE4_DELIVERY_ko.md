# 오픈월드 Stage 4 리소스 납품

2026-12-03. 그래픽 요청서 12월 2일 보강분과 Stage 4의 GFX-11~16, 도로 요청서 12월 3일 후속분을 반영했다. 신규 모델·변형 33종과 기존 모델 수정 7종을 각각 LOD0·LOD1·LOD2·ShadowProxy로 제공한다. [환경·차량 Blender 원본](../Source/OpenWorld_Stage4.blend) · [NPC Blender 원본](../Source/Characters/StoryCharacters_v4.blend) · [GLB 검수](../Validation/openworld_stage4_delivery.json)

| 대상 | 납품 내용 |
|---|---|
| 지형·암석 | 행성별 암석 4종, 12월 2일 바이옴 지형 4종, Stage 4 암석·지형 5종. 1024² 반복형 BaseColor·Normal·ORM 텍스처를 제공한다. [지형·구름 시트](../Archive/ReferenceMedia/Preview/OpenWorldV4/SurfaceMaps.png) |
| 구름·월드 효과 | 1024² 뭉게구름과 512² 엷은 구름 RGBA 아틀라스. 수로 흐름·거품과 소실 구역 왜곡·불투명도는 512² 선형 텍스처로 분리했다. |
| 도로 | 지하차도 포털·내벽, 독립 고가 거더·복선 교각과 난간, 램프 끝 난간, 1/2차선 회전교차로, 개척지 도로 마감. [도로 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/Roadworks_v4.png) |
| 외곽 수로 | 이끼·물때 재질을 넣은 8m 제방, 9.2m 인도교, 이동 게이트를 분리한 수문. [2장 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/StoryAct2_Waterway_v4.png) |
| 차단 설비와 관문 외부 | 고압 차단기, 열린 출입구와 통신 안테나가 있는 벙커, 왜곡 효과를 부착할 수 있는 진입 아치. [3장 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/StoryAct3_Cutoff_N0_v4.png) |
| 관문 내부 | 4×4m 흑요석 바닥, 6m 코어 파일런, 정상·파손 결합 노드, 중심 피벗이 있는 모노리스. 코어의 흡수·정지 발광 슬롯을 분리했다. [4장 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/StoryAct4_GateN0_v4.png) |
| 소실 구역 | 8m 아스팔트·현무암 단절면, 발광 슬롯이 있는 경계 계측 삼각대. [에필로그 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/Epilogue_LossZone_v4.png) |
| 개척지 | 8×8m와 12×10m 철골, 발굴 잔해 3종, 탑승 게이트와 시안 유도등이 있는 전용 비행체 패드. [개척지 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/Frontier_Construction_v4.png) |
| NPC·수송차 | 마라 조끼, 카인 전술 방호복, 유적 탐사대 계측 배낭과 4인승 약탈자 수송차. [NPC 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/StoryCharacters_v4.png) · [수송차 미리보기](../Archive/ReferenceMedia/Preview/OpenWorldV4/Vehicles.png) |
| GFX-16 검토용 | 기존 64×64 재질 4종을 재현한 PNG 아틀라스와 타일 좌표. 원경과 캐시 변경은 게임 통합 후보로 남는다. |

## 접속·피벗

- Blender 좌표는 미터 기준 +X 전방, +Y 좌측, +Z 상단이다. GLB는 표준 +Y 상단을 사용하고, 납품 JSON의 수치와 소켓은 Blender 좌표다.
- 지하차도는 -5.4m 노면, 4.6m 통과 높이와 1.0m 천장 덮개를 기준으로 한다. 보도 포함 17.6m형과 차도 전용 12.8m형이 있다. 컷어웨이는 `roof_slab`과 포털의 `roof_guide`를 함께 표시하거나 감춘다.
- 고가 부품은 16m 컬렉터 도로의 17.6m 전체 폭 및 12.8m 차도와 맞는다. 노면 +8.4m, 거더 1.35m, 난간 0.78m이며 교각 간 열린 폭은 8.14m다. 램프 끝 난간은 +7.056m에서 +8.4m로 올라간다.
- 회전교차로 진입부마다 포장·보도·횡단보도를 나눴다. 비직각 도로 연결 시 해당 진입부 세 노드를 같은 위치와 각도로 옮긴다. 회전 차도와 중앙섬은 별도로 유지한다.
- 수문은 +Z 방향으로 슬라이드한다. 수송차의 후방 램프와 중첩 연장판은 부모·자식 피벗을 사용한다. 두 단계의 각도·이동량과 운전석·보조석·후방 2석의 소켓을 함께 제공한다. 탑승 패드의 통과 구역과 착륙·탑승 소켓도 같은 명세에 있다. [환경·차량 좌표 및 가동부 명세](openworld_v4_assets.json)

## 기존 리소스 보정

Erma·Seira·Orren 암석은 기존 실루엣과 LOD 삼각형 수를 유지하고, 각 표면의 평면 UV를 1m당 1타일로 변경했다. 상층 건물 3종의 그레이팅은 서비스 부속에만 남겼다. LOD0 보존 면적은 모델별 약 0.014%~0.200%, 최대 UV 반복은 6회다. 광장 타일은 상판 높이 0m, 중심 기준 X/Y ±4m로 정렬했다. 기존 GLB 경로와 Blender 프로젝트에 적용했다. [보정 수치](openworld_v4_corrections.json) · [텍스처 레이아웃·색 공간](openworld_v4_textures.json)

## 캐릭터 연결과 검수

조끼와 방호복은 현재 프로젝트의 Mixamo 22본 마스터와 본 순서·부모 계층·역바인드 행렬을 공유한다. 팔까지 덮는 안쪽 소매를 의복에 포함했다. 조립 시 의복 아래 몸통·상완·전완을 가리고 기존 머리·손 등의 스킨을 사용한다. 탐사대 배낭은 `Back` 소켓에 장착하는 강체다. 기존 Idle, Walk, Run, Aim, Dodge, Support 클립에서 각 세 시점을 Blender로 검사했다. 두 의복의 36개 샘플은 노출된 목·손 영역과 교차하지 않았다. 의복 아래 몸통과 팔에서 발생한 교차는 별도로 기록했다. [3계층 조립 및 포즈 검사](openworld_v4_characters.json)

GLB 전체의 삼각형 수, 축, 재질 파일, UV·탄젠트와 접속 치수를 검사하고 Blender 재가져오기로 확인했다. 신설 리소스의 런타임 팩 등록, 오픈월드 배치, 컷어웨이·충돌·발광 적용과 실제 게임 화면 검수는 게임 통합에서 이어진다. 광산 입구는 기존 오르딘 납품본을 사용한다. [광산 입구 납품 기록](WARP_AND_MINE_LANDMARKS_ko.md)

2026-12-08 후속 검수에서 Stage 4의 모델 등록을 확인했다. 네레우스·아르카 리소스 6종을 추가하면서 Stage 4 Blender 재가져오기 검사 범위를 184개 GLB로 갱신했다. [후속 납품과 PBR 적용 기록](RUNTIME_SURFACES_AND_SAGA_ko.md)
