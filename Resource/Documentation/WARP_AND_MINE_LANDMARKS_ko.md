# 워프 스테이션·오르딘 광산 갱구

2026-11-29. 그래픽 요청서 7.7·7.8절에 맞춰 두 실측 조립체를 제작했다. Blender 파일에 검토 장면, 파츠별 LOD 컬렉션, 작은 체결부를 보존한 편집용 상세 원본을 담았다. 기존 콜로니 트림과 광산 암반 PBR을 사용하며, GLB의 텍스처 연결은 현재 `Export` 폴더 구조를 기준으로 한다. [Blender 원본](../Source/Warp_Station_And_Mine_Entrance.blend)

| 에셋 | LOD0 | LOD1 | LOD2 | 그림자 프록시 |
|---|---:|---:|---:|---:|
| `Warp_Station_v4` | 2,076 | 1,212 | 508 | 340 |
| `Ordine_Mine_Entrance_v4` | 1,574 | 1,010 | 298 | 250 |

워프 스테이션은 대지 지름 6.68m, 플랫폼 지름 3.60m, 파일런 높이 약 4.82m다. 플랫폼 윗면은 원점보다 0.129m 높고 램프는 둘레의 0.037m 보행면과 이어진다. 기초 스커트는 −0.35m까지 내려간다. 두 파일런을 뒤쪽에 두고 지면 중앙의 반경 2.2m를 비웠다. 콘솔 중심은 +X 2.64m다. 바닥 코일·파일런 코어·콘솔 화면의 발광 슬롯 3개에 대기·등록·전송 상태별 색과 출력을 지정했다. [워프 미리보기](../Archive/ReferenceMedia/Preview/ColonyV4/Warp_Station_v4.png) · [LOD0 GLB](../Export/ColonyV4/Landmarks/Warp_Station_v4_LOD0.glb)

광산 갱구는 암반, 보강 아치, 뒤쪽으로 열린 목부, 보행면, 경고등을 포함한다. 기존 `mq00_mine` 입장 위치를 원점에 맞추고 +X를 바깥쪽, −X를 굴착 방향으로 둔다. 폭 4.0m와 높이 3.0m의 보행 통로를 확보했다. 앞뒤 접근점과 양옆 충돌 후보를 함께 기록했다. `Mine_AccessSupport` 지원동은 별도 배치할 수 있다. [갱구 미리보기](../Archive/ReferenceMedia/Preview/ColonyV4/Ordine_Mine_Entrance_v4.png) · [LOD0 GLB](../Export/ColonyV4/Landmarks/Ordine_Mine_Entrance_v4_LOD0.glb)

GLB 8개를 Blender에 다시 가져와 삼각형 수, 재질 슬롯과 텍스처 참조를 대조했다. 모든 단계에서 워프 패드의 방사형 여유 384건, 갱구의 정면 개방 80건과 바닥 연결 72건을 검사했다. 별도 시험 팩에서 두 LOD0의 변환과 삼각형 수를 확인했다. 실제 게임의 모델 슬롯, 전송 발광, 지형과 입장 충돌 연결은 적용 단계에서 검수한다. [LOD·좌표·발광 계약](warp_and_mine_landmarks.json)


## 게임 연결 기록 — 2026-11-29

두 LOD0을 현행 v4 팩에 포함하고 `colony_v4/Warp_Station_v4`, `colony_v4/Ordine_Mine_Entrance_v4`로 바인딩했다. 행성 장면에서 기존 임시 콘솔/표식 대신 실측 모델을 배치하며, 구면의 접평면 방향과 높이에 맞춘다. 워프의 등록 상태 발광과 중앙 보행 패드·둘레 램프 높이, 세 개의 파일런/콘솔 충돌 후보, 광산 양옆 암반/지지대 충돌 후보를 적용했다. 중앙 도착 영역과 광산 통로는 열어 둔다.

엔진의 기존 v4 LOD/그림자 프록시 생성 경로를 사용하며, 별도 납품된 LOD1/2·ShadowProxy와 편집 원본은 보존한다. 런타임 팩(322에셋) 변환·검사와 CPU 게임 검증을 통과했다. 이 기록은 새 모델의 실제 GPU 화면/성능 검수를 완료했다는 뜻이 아니다.
