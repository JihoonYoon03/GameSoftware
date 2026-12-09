# 실측 건물과 추가 동작 납품

2026-11-23. GFX-02의 실측 건물 14종과 GFX-04의 지원 동작 8개를 제작했습니다. 앞선 이동 요청에서 빠졌던 90도 전환, 달리기 180도 반전, 조준 출발·정지 12개도 제작했습니다. [그래픽 제작 요청](../RENDER_RESOURCE_REQUEST.md) · [애니메이션 제작 요청](../ANIMATION_BLEND_REQUEST.md)

| 구역 | 새 실측 건물 |
|---|---|
| 시내 | 연립 주거 3층, 정비소 1층, 의료소 2층 |
| 소도시 | 물류센터 2층, 교통관 3층, 시장 2층 |
| 대도시 | 복합 주거 12층, 행정·상업 14층 |
| 항성계 수도 | 관문 행정 16층, 공공 포럼 4층 |
| 개척지·광산 | 현장 작업장, 운송 시설, 폐중계소, 광산 출입 지원동 |

각 건물에 실제 층고와 독립 노드를 사용했습니다. 기준 지면은 Z=0이고 보이는 바닥은 Z=0.06m입니다. 출입 경사로는 길이 1.2m이며 차량 출입구가 있는 건물은 보행용 개구부를 따로 제공합니다. 건물별로 대지 후퇴선, 지붕 가림, 보행·차량 접속점, 벽 충돌과 열려 있는 진입로를 기록했습니다. 상층은 외부 렌더와 가림용 표준 층으로 구성했습니다. [건물 편집 원본](../Source/Measured_Buildings.blend) · [14종 미리보기](../Archive/ReferenceMedia/Preview/MeasuredBuildings/catalogue.jpg) · [실측 프리팹·접지 계약](measured_buildings.json)

이 14종은 v3 호환 단일 상세 단계 납품본이며 파트별 실측 최대 144삼각형입니다. v4 납품으로 전환할 때 건물 유형에 맞는 LOD1·LOD2와 그림자 프록시를 제작해 검수합니다. [폴리곤 예산표](POLYGON_BUDGET_ko.md)

기존 HUMAN_7H 23본과 바인드를 공유합니다. 기존 캐릭터 GLB에는 98개 클립이 있고, 새 지원·전환 클립 20개는 기능별 공용 뱅크 두 개에 있습니다. Blender 원본의 검토 장면은 47~50번입니다. 두 공용 GLB를 Blender로 다시 가져와 20개 동작을 확인했습니다. [애니메이션 편집 원본](../Source/Civic_Animations.blend) · [전환 미리보기](../Archive/ReferenceMedia/Preview/Support/directional_transitions.gif) · [재가져오기 검사](../Validation/model_and_motion_roundtrip.json)

| 동작 | 내용 |
|---|---|
| 처치 | 진입 0.80초, 반복 1.20초, 복귀 0.70초. 왼손은 환자 몸통에 닿고 오른손은 스캔 제스처를 합니다. |
| 점검 | 진입 0.50초, 반복 1.40초, 복귀 0.50초. 기존 단말의 입력부를 보면서 오른손을 내밉니다. |
| 운반 | 대기 2초와 걷기 1초 루프. 기존 `Interior_Med_Kit`을 공용 케이스로 사용하고 오른손 부착점과 양손의 접점을 맞췄습니다. |
| 방향 전환 | 180도 반전 2개, 90도 전환 2개, 조준 전후좌우의 출발·정지 8개. 반전 검토 장면에 별도 배우 회전 경로와 지지 발 표식을 제공합니다. |

처치의 1.8m와 점검의 0.9m는 게임의 대상 탐색 최대 거리입니다. 실제 작업 자세를 맞춘 배치와 측정한 손 간격은 계약에 기록했습니다. 단말의 선택된 표본에서는 손끝이 입력부 위 약 4cm에 위치합니다. 게임 측 작업 위치 선택과 중단 블렌드에서 이 배치를 사용합니다. 회복·보상·이동·yaw는 게임이 결정하며 클립 표식은 시각용입니다. [지원 클립·부착점](support_animation_bank.json) · [전환 위상·접지](directional_transitions.json)

동작은 기존 리그에 직접 키를 작성했습니다. 믹사모에서 무릎을 낮춰 살피는 자세, 오른손 입력, 상자를 든 대기·보행과 달리기 180도 반전 미리보기를 참고했습니다. [무릎 동작](https://www.mixamo.com/#/?page=1&query=kneel&type=Motion%2CMotionPack) · [입력 동작](https://www.mixamo.com/#/?page=1&query=button&type=Motion%2CMotionPack) · [운반 동작](https://www.mixamo.com/#/?page=1&query=carry&type=Motion%2CMotionPack)

RoadPlan 88개 모듈에는 렌더 파츠 묶음, 원본 UV 상태, 페인트 윗면 삼각형 인덱스를 제공합니다. 차량·비행체 9종의 기본·대체 조립에는 공용 손상 마스크와 기존 파츠의 바인드 피벗을 기록했습니다. 기존 자산의 전환 우선순위는 실제 장면에서 측정하고, 신규·리메이크 v4 자산에는 R2 납품 기준을 적용합니다. [RoadPlan 렌더 계약](road_render_handoff.json) · [차량 손상 계약](vehicle_damage_handoff.json)
