# 네레우스·아르카 리소스 및 PBR 검수

2026-12-08. 최신 그래픽·도로·애니메이션 요청서와 게임의 리소스 등록을 대조했다. 기존 Stage 4 모델과 요청된 공유 애니메이션 클립의 납품을 확인했다. 광산 입구는 기존 오르딘 전용 모델을 사용한다.

## 추가한 모델

| 장소 | 모델 | 형태 |
|---|---|---|
| 네레우스 지표 | `prop_rock_nereus_v4`, `prop_plant_nereus_v4` | 낮은 퇴적암과 활 모양으로 휘는 해조류 |
| 네레우스 N4 | `N4_TidalAnchor_v4` | 넓은 기단, 격리 링, 낮은 청록색 코어 |
| 아르카 지표 | `prop_rock_arka_v4`, `prop_tree_arka_v4` | 층이 갈라진 절벽 암석과 가는 고지대 잎 |
| 아르카 N00 | `N00_OriginCore_v4` | 세 기둥, 호박색 발광 띠, 긴 결정 코어 |

모델별 LOD0·LOD1·LOD2·ShadowProxy를 내보내 총 24개 GLB를 제작했다. 행성별 지표 프롭 및 N4·N00 스토리 상호작용 지점에 등록했다. [Blender 원본](../Source/SagaWorlds_v4.blend) · [렌더](../Preview/OpenWorldV4/SagaWorlds_v4.png) · [모델과 LOD 명세](openworld_v4_assets.json)

## 기존 게임 모델의 PBR

기존 게임 모델 376종에서 UV가 있는 렌더 메시 영역 6,440개를 검사했다. 이 중 2,986개에 Base Color·Normal·ORM의 한 개 이상 채널이 비어 있었다. 런타임 팩을 만들 때 원본 GLB에 있는 맵과 UV를 읽고 빠진 채널에 재질별 공유 맵을 연결한다. 금속, 고무, 유리, 천, 피부, 아스팔트, 암석 등 15개 재질군에 256×256 Base Color·Normal·ORM을 제작했다. ORM의 R·G·B는 각각 AO·Roughness·Metallic이다. 차량 캐노피는 PBR 텍스처 샘플링 후 각도에 따른 기존 반사색을 적용한다. 신규 모델의 PBR 맵은 Blender 원본과 GLB에도 연결했다. [공유 맵](../Export/Textures/RuntimeSurfaces/) · [재질 연결표](runtime_material_bindings.json)

## 검수

게임 팩에 등록된 모델 382종과 렌더 메시 영역 6,552개에서 Base Color·Normal·ORM 연결, UV 수치, UV 삼각형 면적을 검사했다. 미연결 채널과 면적이 0인 UV는 각각 0건이었다. Stage 4 GLB 184개를 Blender로 다시 가져왔으며 신규 GLB 24개도 포함했다. [Blender 재가져오기 결과](../Validation/openworld_stage4_delivery.json)

2026-12-09. 노멀맵의 방향을 모델의 회전·스케일 좌표로 계산해 월드 원점 이동에도 조명이 유지되게 했다. 노면·경계·차선 도색의 밝기를 기존 화면과 맞췄다. 카메라 이동 전후에 허용 오차를 넘게 변한 픽셀은 19,841개로, 기준 20,480개 이내였다. Release 빌드와 리소스 팩 무결성 검사, `ResourceAssets`·`ResourceLoading`·`RenderQueueSmoke`·`RenderingWGL`·`RenderingGLFW` 다섯 검사를 통과했다.

재현 명령은 저장소 루트에서 실행한다.

```powershell
node tools/pack-resources.mjs --audit-materials
node tools/pack-resources.mjs --check
node tools/check-resource-pack.mjs
```

얼굴 시안 12종은 카툰 두상 검토 프로젝트에서 확인할 수 있다. 제작 이미지와 일회성 도구의 원래 경로와 보관 위치는 이동 목록에 기록했다. [두상 검토 파일](../Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Projection.blend) · [제작 이력](../Archive/README.md)
