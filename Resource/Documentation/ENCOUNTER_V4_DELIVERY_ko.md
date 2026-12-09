# 광산 수호자·필드 생태·전투 효과 납품

2026-12-01. 그래픽 요청서 7.9·7.10, 애니메이션 수호자·필드 항목, UI-31을 반영했다. [편집 가능한 Blender 원본](../Source/Encounter_V4.blend) · [모델 미리보기](../Archive/ReferenceMedia/Preview/Encounters/Encounter_Roster.png)

**모델과 동작.** 수호자 정예·보스, 공명 포식자, 관측소 방어 드론, 공명 둥지, 붕괴한 광맥, 탄화된 보급함을 제공한다. 각 자산은 1:1 미터 단위의 LOD0~2 및 그림자 프록시로 제공하며, 조립과 피격 기준, 가동 부위, 발광 재질, 총구와 공명핵 소켓은 계약 파일에 기록했다. 수호자 13, 포식자 6, 드론 5, 둥지 3개가 고유 동작이며 정예·보스는 13개를 공유한다. 둥지의 정상·균열·파괴는 같은 외피와 공명핵을 사용한다. [모델·클립·소켓 계약](encounter_v4.json)

수호자와 포식자, 드론의 기존 골격은 각각 VeilWalker, RiftGrazer, Warden Survey를 재사용했다. 2026-12-01에 Blender 원본의 `Run`/ `Attack_Fire`, `Walk`/ `Attack_Melee`, `Flight_Idle`에서 교대 접지, 앞다리 들기, 짧은 반동, 베이스 부유를 실제 프레임에서 대조했다. 새 비인간형 클립은 해당 리그에 직접 키를 제작했다. 둥지는 외피 힌지와 공명핵을 위한 5본으로 제작했다. [기존 동작이 있는 리소스 원본](../Source/Erma_Resource_Library.blend)

**전투 타이밍.** 돌진 전조 1초, 발산 전조 2초, 흡수 4초를 고정했다. 3연속 돌진은 매 회차 새 경로 전조를 거치며 중간에는 다음 전조 시간 안에서 포즈를 섞고 최종 돌진 뒤에 감속 포즈를 쓴다. 진행 방향과 충돌, 탄환 생성과 부화는 게임 상태에 따르고 루트는 제자리에 둔다. 정면·측면과 쿼터뷰, 돌진 전조를 Blender에서 확인할 수 있다. [정면](../Archive/ReferenceMedia/Preview/Encounters/Guardian_Front.png) · [측면](../Archive/ReferenceMedia/Preview/Encounters/Guardian_Side.png) · [돌진 전조](../Archive/ReferenceMedia/Preview/Encounters/Guardian_Charge_Warning.png)

**효과와 UI.** 알파와 발광을 분리한 1024² 아틀라스 2장에 16종 타일을 넣고 타일마다 12px 여백을 적용했다. 돌진 띠는 화살표와 두 경계, 발산 위험 범위는 끊긴 테두리, 안전 구역은 닫힌 원을 사용한다. 투사체와 궤적은 실제 탄환 위치를 참조한다. UI는 보스 체력·흡수·광폭화와 행동 안내를 표시하고 채굴과 보급함의 유효 폭·정밀 구간·실패 횟수를 런타임 값으로 받는다. [효과 계약](encounter_vfx_v4.json) · [효과 타이밍 영상](../Archive/ReferenceMedia/Preview/Encounters/Encounter_VFX_Timing.gif) · [UI-31 계약](../UI/Source/mine_combat_ui.json)

내보낸 GLB 28개를 Blender에서 다시 열어 삼각형 및 재질 슬롯을 확인했다. 기존 본 계층·상대 바인드, 60Hz 출력 길이·루프 접합·고정 루트와 전조 중 발 접지를 검사했다. 보스의 공명핵과 턱이 겹치는 부분은 공명핵을 낮춰 수정하고 전조·돌진·흡수·격파 중 45개 포즈를 다시 검사했다. UI 아틀라스의 크기와 기존 스프라이트 보존을 검증했다. 실제 게임의 클립·효과·UI 상태 연결, 벽 깊이 가림과 HUD 겹침은 게임 통합에서 확인한다.
