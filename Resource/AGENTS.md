# Resource 모델링·내보내기 지침

사용자가 정정한 제작 원칙: **디테일을 먼저 제작한 뒤 불필요한 폴리곤을 정리한다. 한도를 맞추려고 파트를 쪼개거나 GLB 파일을 늘리지 않는다. 불가피하면 작은 장식 디테일을 일부 줄이고, 미세 볼트·패널선·봉제선은 공유 Normal/ORM/Trim 텍스처로 표현한다.**

- **2026-11-23 개정 (v4 렌더링 최적화 R1~R4 적용 기준):** 신규 및 CQ-11 리메이크 자산은 **EBO·정점 압축(R1) + LOD0~2·그림자 프록시(R2) + 계층/Hi-Z 오클루전·MDI(R3) + PBR 텍스처 배열(R4)** 적용을 전제로 규모별 상향을 적용한다.
  - **개별 파츠 1개(LOD0):** 대각선 길이 기준 **400 / 800 / 1,500 / 3,000 / 5,000삼각형**. 크기 구간과 각 LOD 상한은 [폴리곤 예산표](Documentation/POLYGON_BUDGET_ko.md)를 따른다.
  - **완성 조립 메시 1개(LOD0):** 바닥 타일 `64` / 소품·헤어 `1,200` / 식생 `2,000` / 설비 `4,000`(대형 `6,000`) / 도로 모듈 `5,000`(대형 램프 `12,000`) / 크리처 `8,000` / 지상 차량·일반 NPC `12,000` / 플레이어·주연 `18,000` / 비행체 `20,000` / 소·중형 건물 `40,000` / 대형 랜드마크 `100,000~120,000삼각형`. LOD와 그림자 프록시는 종류별 예산표와 R2 납품 규칙을 적용한다.
- **기존 v3 유지분 호환:** R1~R2가 게임 엔진에 통합되기 전까지 기존 2,293개 파트의 납품 검증은 `Documentation/part_polygon_budgets.json`(최대 200삼각형)을 유지한다. 상세 기준과 전환 게이트는 `Documentation/POLYGON_BUDGET_ko.md`와 [RENDER_RESOURCE_REQUEST.md](RENDER_RESOURCE_REQUEST.md) 7절을 따른다. 단일 원래 파트의 모든 재질 프리미티브를 합산한다. 보편적인 파트당 300폴리곤 업계 표준을 가정하지 않는다.

## 제작 순서

- 3D 모델링에 전달할 콘셉트 아트와 정면·우측면·상면 도면은 [레퍼런스 도면 제작 지침](Documentation/MODELING_REFERENCE_GUIDE_ko.md)을 따른다.

### 2026-11-23 이후 조립·텍스처·LOD 제작 기본 계약

- 최신 요청/설계 기준은 [RENDER_RESOURCE_REQUEST.md](RENDER_RESOURCE_REQUEST.md)의 2026-11-23 정리와 1~7절이다.
  신규 작업 전에 납품/게임 연결/검수 상태를 대조하고 이미 존재하는 메시·클립을 중복 제작하지 않는다.
- 제작 원본은 재사용 파츠·프리팹을 유지한다. 색상/오염/장비 조합마다 완성 GLB·메시·텍스처를 복제하지 않는다.
  안정적인 파트/재질/이미지/리그 ID와 의존성을 납품하고, 정적 결합 가능 부위와 실제 가동/부착 부위를 구분한다.
- 텍스처는 공유 재질군·타일형/trim/소품 atlas를 용도에 맞게 사용한다. UV·탄젠트·맵별 색 공간/채널·밉/패딩·alpha/그림자·예상 메모리와 재질 슬롯을 함께 검수한다.
  v4 캐릭터 납품본은 LOD0~LOD2와 그림자 프록시에서 BaseColor·Normal·ORM 연결을 유지한다. 화면·표시등처럼 발광이 필요한 부위에는 Emissive를 연결한다.
  새 건물/차량/인물은 시범 세트의 공유 계약을 확인한 뒤 확장한다. 신규/CQ-11 v4 자산에는 [폴리곤 예산표](Documentation/POLYGON_BUDGET_ko.md)의 파트·조립체 상한과 LOD·그림자 프록시 요구 사항을 적용한다. 한도 우회 분할은 금지한다.
- 오프라인 결합·게임용 중복 제거·EBO/정점 압축·LOD 전환·압축/밉/증분 캐시·로더/셰이더/업로드 예산 연결은 게임 통합 작업(R1~R4)이다.
  요청서의 새 v4 계약을 현 v3 로더가 이미 지원한다고 가정하거나, 모델링 작업에서 게임 코드/Runtime을 함께 변경하지 않는다.
- 게임 렌더러는 2026-11-23 OpenGL 4.5 Core / GLSL 4.50 1차 전환을 완료했다(`GAME_DOCUMENTATION.md` 52절). R1~R4에서 EBO·LOD·Hi-Z 오클루전·MDI(필요 시 OpenGL 4.6 / GLSL 4.60)·Texture2DArray를 순차 확장하며, 실제 통합은 게임 통합 담당이 수행한다.

### 기존 원본 보존·최적화 순서

1. 실제 크기·용도·조립 단위를 정하고, 실루엣뿐 아니라 패널 분할·곡면·모서리·체결부·흡배기구·힌지·센서 등 필요한 디테일을 먼저 제작한다. 원본 단계에는 납품 상한을 강제하지 않는다.
2. 편집 가능한 디테일 원본을 최적화본과 별도로 보관한다. 최적화로 디테일을 잃었는지 항상 원본과 비교할 수 있어야 한다.
3. 같은 고정 부품에 완전히 가려진 내부 면, 중복 정점, 불필요한 평면 분할부터 정리한다. 곡률·재질 경계·법선·UV·스킨·가동부·접속면을 보존한다. 움직여서 드러날 수 있는 면을 삭제하지 않는다.
4. 숫자에 맞추는 전역 Decimate나 임의 비율 감축을 기본으로 사용하지 않는다. 같은 파트 안에서 곡률·재질·관절·접속을 보호하며 면 배치를 정리하고 전후를 비교한다.
5. 납품 대상 버전의 상한을 넘으면 같은 파트의 토폴로지를 정리한다. v3 호환 납품은 최대 200삼각형의 파트별 예산을 적용하고, v4 자산은 크기별 파트 예산과 종류별 조립체 예산을 모두 검사한다. 초과 시 나사·봉제선·작은 홈·트림부터 정리해 외곽 곡면과 실루엣을 보호한다. 특히 추진장치의 원래 곡선 분할을 보존한다. 한도를 맞추기 위한 파트 분할·companion 생성·추가 모델 파일은 금지한다. 상한을 채우기 위한 면도 추가하지 않는다.
6. 원본/최적화본 수치와 보존 검사 결과, 실제 GLB 검사·재가져오기·렌더 미리보기를 남긴다.

## 도구·저장

- 애니메이션 제작의 기본 레퍼런스는 Mixamo의 공개 동작 미리보기(`https://www.mixamo.com/`)이다. 제작 전 해당 동작을 실제로 확인하고 클립 이름·확인 날짜·참고한 자세/타이밍을 납품 문서에 기록한다. 기존 리그에 직접 키를 제작하는 경우와 파일을 가져와 리타기팅하는 경우를 구분해 적는다. 레퍼런스를 확인할 수 없으면 확인했다고 주장하지 않는다.
- 추가 모션은 최신 요청서 `ANIMATION_BLEND_REQUEST.md`와 납품 목록을 대조해 선정한다. 이미 있는 후진/스트레이프를 중복 제작하지 않는다. 새 상체 레이어는 기존 하체와 59개 선행 클립, 23본·바인드·스킨·부품을 보존한다. 이후 추가된 클립도 같은 보존 원칙을 적용한다.

- 재사용 제작 모듈: `Tools/detail_mesh_pipeline.py`. `build_air_city_expansion.py`, `build_refined_city_assets.py`, `build_character_detail_expansion.py`에 적용되어 있다. 지상 차량 5종·비행체·도시 프롭·선별한 기존 건축/가구·새 건축 5종과 인체 관련 기존 785개 파트를 갱신했다. 생물·통행로 전체를 다시 제작한 상태는 아니다.
- 상세 원칙·현재 적용 범위: `Documentation/MODELING_PIPELINE_ko.md`.
- Blender의 `17_Detail_Sources`에 개별 원본, `18_Detail_Comparison`에 이전/원본/최적화 비교가 있다.
- 후속 갱신의 원본은 `24_Refined_Detail_Sources`, 유리창 비교는 `22_Legacy_Asset_Refinements`, 건물 5종은 `20_Architecture_Styles`에 있다. 유리 패널+실링은 프레임의 별도 companion이며 같은 본으로 조립한다. 각 `Parts` GLB는 독립 메시 하나를 유지한다.
- 캐릭터 상세 원본은 `25_Character_Detail_Sources`, 비교·확대·머리 검토는 `26_Character_Detail_Comparison`~`28_Character_Head_Study`에 있다. 인체 관련 854개 파트는 기존 785개 교체 + 흉부 외장/하네스 69개이다. `character_detail_assemblies.json`에 따라 Torso와 대응 OuterAssembly를 함께 조립한다. 23본·15클립·피부색·장비 오프셋을 유지하고 새 스킨을 원본과 대조한다.
- 횡단보도 페인트 `Transit_CrosswalkPaint_2L/4L/6L`과 `Road_Crossing_Paint_2m`는 노면·보행로를 포함하지 않는다. 보행로는 별도 모듈을 연결한다.
- 새 도시계획 도로는 `ROAD_MODULE_REQUEST.md`를 따른 `road_plan_v1` 확장이다. `Tools/build_road_plan.py`와 공통 상세 파이프라인을 사용한다. 2/4차선·T4+4+2·T2·X2·R7/18/36 곡선·110m 램프·고가·별도 보도/구조물의 P0/P1 88개 모듈, 428개 독립 파트이다. `Documentation/ROAD_PLAN_ko.md`, `road_plan_modules.json`, `road_plan_examples.json`이 현재 계약이다. `Export/RoadPlan`과 독립 `Source/RoadPlan_Modules.blend`로 납품한다. 형상은 `asset_id`로 식별한다.
- 도로계획 확장은 노면 8m 상승형(구조 포함 하부 7.6m)과 권장 8.4m 상승형(하부 8m)을 함께 제공한다. 두 램프 최대 경사는 9% 이내이다. 8.4m형은 게임 그래프 고도 4.2월드 단위와 함께 통합해야 하며 모델링 도구가 게임 코드/Runtime을 수정하지 않는다. 180m 고가는 16m×11+4m 마감으로 조립한다. 지상/고가 level은 분리하고 교각은 도로·보도 예약 공간 밖에 둔다.
- RoadPlan 독립 파일은 append 전용 데이터 라이브러리가 아니라 바로 열리는 일반 프로젝트로 저장한다. `road_plan_source.write_project`의 인메모리 정리는 마스터 저장 후 독립 도로 프로젝트에만 저장한다. 메인 원본의 기존 자산과 기본 장면은 보존한다.
- 재제작 순서: 공통 원본 → air/city → transit → refined city → character detail. 앞 단계 제작 도구는 뒤 단계의 조립체를 자동 갱신하지 않으므로 뒤 단계를 다시 실행하고 검증한다.
- 기존 라이브러리를 열어 해당 제작 도구가 소유한 데이터만 갱신한다. 다른 확장·본·재질·조립 데이터·기본 진입 장면을 보존한다.
- 도시 반응 애니메이션은 `Tools/civic_motion.py`, `build_civic_animations.py`가 소유한다. 인체는 기존 43개 + 조준 이동 16개 + 권총 운반/재장전 4개의 총 82클립(기존 63 + 가감속 19)이며, 차량 반응 액션 21개를 유지한다. 권총 확장은 `Tools/pistol_layer_motion.py`, `build_pistol_layers.py`, `publish_pistol_layers.py`, `append_pistol_animations.py`가 소유하며 `Documentation/PISTOL_LAYERS_ko.md`를 따른다. 방향별 이동은 `Documentation/aim_locomotion_blending.json`을 따르며 몸의 조준 방향을 고정하고 위상을 공유한다. `Documentation/civic_animation_contract.json`과 `CIVIC_ANIMATION_GUIDE_ko.md`를 따른다. 30fps 편집 타임라인에 반 프레임 키를 두고 GLB는 60Hz로 샘플링한다. 원래 본/바인드/메시/스킨/장비 오프셋과 메인 진입 장면은 보존한다. `Source/Civic_Animations.blend`는 직접 열어 재생하는 별도 검토 프로젝트다. 게임이 합성하는 Ride와 이름이 겹치지 않도록 새 기준은 Ride_Base이며 자동 연결하지 않는다. 새 반응의 루트 이동·yaw, 차량 차체/좌석 이동을 만들지 않는다.
- 파트 공통 원점·미터 단위·축·본 이름과 통행로 접속 좌표를 지킨다. 원점 재중앙화와 임의 비율 변경을 하지 않는다.

## 확정된 아트 방향

- SF 개척지 스타일. 비행체는 분절된 부상 필드와 발광 코어를 사용하며, 현대적인 노출 로터·프로펠러를 다시 넣지 않는다.
- 차량 신호기는 지지대 없이 공중에 뜬다. 보행자 신호는 도로 표면의 바닥 홀로그램으로 표현한다. 보행자 신호 헤드·기둥을 추가하지 않는다.
- 사용자 요청 범위에 맞춰 제작하고, 다른 작업에서 변경 중인 게임 코드·Runtime 캐시를 모델링 작업에 함께 수정하지 않는다.

- 2026-10-29 가감속 확장은 `Tools/acceleration_motion.py`, `build_acceleration_animations.py`, `publish_acceleration_animations.py`가 소유한다. 기존 63개를 보존해 총 82클립이다. `Documentation/ACCELERATION_ko.md`, `acceleration_blending.json`을 따른다. 전환 종료는 실제 저장된 타깃 루프의 위상과 일치시킨다. 무장 시 새 하체와 기존 권총 운반/조준 상체를 합성하며, 비무장 기본 모션에는 무기를 표시하지 않는다. 원본 두 파일에 44번 검토 장면을 추가하고 기존 진입 장면을 유지한다.
- 2026-11-09 CQ-05B 회피 스텝은 `Tools/dodge_motion.py`와 `build_dodge_animations.py`가 소유한다. 기존 82개에 방향 8종과 밀어내는 발 2종을 조합한 16개를 더해 HUMAN_7H는 현재 98클립이다. `Documentation/DODGE_STEP_ko.md`와 `dodge_blending.json`에 접지·위상·중단 계약을 기록한다. 배우 이동은 46번 검토 장면의 별도 오브젝트 트랙에서 확인한다. GLB 클립은 루트 이동·yaw 0이며 게임의 배우 이동·충돌을 참조한다.
