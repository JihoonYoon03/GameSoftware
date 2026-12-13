# 인간 역할별 V4 피팅

현재 게임의 파츠 조립과 카툰 얼굴 적용은 [V4 인간 파츠 조립과 카툰 얼굴 적용](CHARACTER_ROSTER_V4_ASSEMBLY_ko.md)에 기록했다. 아래 내용은 남녀별 의복 피팅을 제작한 시점의 기록이다.

2026-12-10. 남성 파일럿은 기존 조종복의 색과 봉제선, 넓은 바이저, 귀컵·붐 마이크와 생명유지 장비를 이어받았다. 두상과 목둘레를 남성 마른형에 맞추고, 어깨 폭·몸통·팔다리 단면을 다시 잡았다. 헬멧 골격과 투명 바이저를 별도 파츠로 유지하고, 손목 장비와 허리·등 부착물은 새 의복 표면에 맞춰 배치했다. [Blender 원본](../Source/Prototypes/Character_Roster_V4_Fits.blend) · [신규 모델 10종 미리보기](../Preview/Prototypes/Character_Roster_V4_Fits.png)

| 역할 | 새 V4 피팅 | 기존 V4 피팅 |
|---|---|---|
| 파일럿 | 남성 | 여성 |
| 탐사자 | 여성 | 남성 |
| 경비 | 여성 | 남성 |
| 의무병 | 남성 | 여성 |
| 연구원 | 여성 | 남성 |
| 광부 | 여성 | 남성 |
| 중장갑 | 여성 | 남성 |
| 민간인 | 남성 | 여성 |
| 기술자 | 남성·여성 공용 로스터용 | 리아 고유 모델 |

게임의 `character/{Male,Female}/{역할}` 18개 항목에 새 두상·얼굴 텍스처·체형을 연결했다. 분리형 두상 `CharacterHeadsV4`의 얼굴 프리셋 12종과 `Cartoon_Portraits` 아틀라스를 각 체형에 맞춰 조립한다. 각 파츠에 LOD0·LOD1·LOD2·ShadowProxy가 있다. 리아의 현장·동료 경로도 같은 여성 기술자 피팅을 쓴다. 전완 스캐너·등 계측팩·허리 공구 케이스는 각각 `forearm.L`, `back_socket`, `pelvis`에 바인딩된다. 옷장과 거래 화면의 인물과 선택형 헤어는 LOD0으로 그린다. [게임 팩 연결](../../tools/pack-resources.mjs) · [캐릭터 렌더링](../../SimpleGame/Drawing.cpp) · [옷장과 거래 화면](../../SimpleGame/Scene.cpp)

헤어는 정수리 최대 8mm 여유를 추가하고 리본 폭을 8% 넓혔다. 옷장의 헤어 6종을 남녀 18개 두상별로 피팅했다. 일반 복장은 옷장·도보·바이크에서 선택한 헤어를 표시한다. 보호 장비가 있는 복장은 옷장에서 헤어를 고를 때 장비를 벗은 상태로 보여주고, 월드에서는 장비를 착용한 조합을 표시한다. 이전 캐릭터 GLB의 23본과 모션을 최신 메시 재생에 사용한다. [선택형 헤어 예시](../Export/CharacterHeadsV4/Player_Explorer_Female/Player_Explorer_Female_SelectableHair.glb) · [리아 시제품 보관본](../Archive/RetiredModels/Export/Prototypes/LegacyPolish/Ria_Engineer_Prototype/assembly.json)

2026-12-14. 기준 자세에서 약 3cm 돌출되던 리아의 목 밑단을 비롯해 18개 피팅의 연결부를 수정했다. 목 밑단을 옷깃 안으로 내리고 옷깃 안쪽 면도 같은 목 본으로 연결했다. 네 단계 LOD와 대기·걷기·뛰기·조준·탑승의 360개 포즈에서 내부 접점을 검사했다. 옷깃 안쪽 경계가 피부 표면 밖으로 나온 최대 거리는 0.35mm였다. [목 연결부 검증](../../build/qa-neck-hair-20261210/neck-after.log)

## 검수

- 원본과 신규 모델을 포함해 GLB 72개를 Blender로 재가져왔다. 23본의 순서·부모 계층·역바인드 행렬이 각 역할의 기존 `HUMAN_7H` 리그와 일치하는지 확인했다.
- 대기·걷기·뛰기·조준·조준 후진·조준 좌측 이동·탑승 동작의 LOD0 포즈 총 252개에서 스킨 변형을 검사했다. 기준 자세에서 머리와 헬멧·바이저도 교차 검사했다.
- Base Color·Normal·ORM과 UV·탄젠트를 검사했다. 최신 두상 72개와 선택형 헤어를 포함한 게임 팩의 캐릭터 메시 영역 954개에서 미연결 텍스처와 면적이 무너진 UV는 0건이었다. [Blender 검수 결과](../Validation/character_roster_v4_fits.json) · [최종 재질 검사](../../build/qa-character-20261210/material-summary.json)
- Release 빌드, 게임 팩의 18개 역할·체형 연결 검사, `ResourceAssets`·`ResourceLoading`·`RenderQueueSmoke`·`RenderingWGL`·`RenderingGLFW`를 통과했다. [회귀 검사](../../build/qa-character-20261210/ctest-final.log) · [옷장](../../build/qa-character-20261210/wardrobe.png) · [상점 거래](../../build/qa-character-20261210/merchant.png)
