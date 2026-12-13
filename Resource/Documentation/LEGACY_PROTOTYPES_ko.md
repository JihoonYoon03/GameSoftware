# 초기 모델 고도화 및 차량·비행체 적용

남녀 개별 두상·의복 피팅과 현재 게임 연결은 [인간 역할별 V4 피팅](CHARACTER_ROSTER_V4_FITS_ko.md)에 기록했다.

리아 기술자와 민간 부상차 쿠페를 각각 한 종 제작했다. 비교 렌더의 왼쪽은 기존 납품본, 오른쪽은 시제품이다. 시제품의 원본, LOD별 조립 GLB, 재질 사용 내역은 별도로 보관한다.

| 시제품 | LOD0 | LOD1 | LOD2 | 그림자 프록시 |
|---|---:|---:|---:|---:|
| 리아 기술자 | 5,257 | 3,427 | 1,857 | 1,566 |
| 쿠페 | 3,542 | 2,138 | 1,474 | 1,222 |

모두 삼각형 수다. v4 규모별 파츠 상한과 조립 한도를 적용했다. 리아의 연속 인체 스킨과 의복에는 모듈러 캐릭터 합산 계약을 적용했다. 갱신한 리아 GLB 4개와 차량·비행체 GLB 64개를 Blender에서 다시 가져와 파츠, 삼각형 수, UV, 탄젠트, 스킨, 재질 의존성을 확인했다. [폴리곤 예산](POLYGON_BUDGET_ko.md)

## 리아 기술자

기술자 작업복을 재킷과 별도 작업 바지로 구성했다. 황색 어깨 패널과 칼라의 경계는 메시 엣지를 따라가며, 가슴·등·소매·황색 패널·칼라·바지 앞뒤는 각각 UV 영역을 사용한다. 어깨 반사 띠와 스티치, 가슴 지퍼와 표식, 무릎 보강은 하나의 1024×1024 작업복 아틀라스에 있다. UV 영역마다 텍셀 12개를 패딩해 이웃 영역의 색이 경계로 들어오는 현상을 줄였다. 팔의 계측 스캐너, 보조 원통이 달린 등 계측팩, 허리 공구 케이스는 각 소켓을 따라 움직인다. 손은 작은 벙어리 작업 장갑으로 표현했다. 바지 끝은 부츠 안으로 들어가고, 그 사이 구간은 같은 하퇴·발 웨이트로 움직인다.

헤어는 옆 가르마에서 쓸어 넘긴 앞머리, 귀를 따라 짧아지는 양옆, 층을 준 목덜미, 정수리로 이어지는 리본 33장으로 구성했다. Blender의 헤어 파츠 하나에서 다섯 버텍스 그룹으로 구역을 선택할 수 있다. LOD0/1/2·그림자 프록시의 헤어는 396 / 198 / 116 / 116삼각형이다. 거리 단계에 따라 리본의 분할과 정수리 가닥 수를 줄였다. 가시 LOD는 1024×1024 RGBA BaseColor, Normal, ORM과 알파 컷오프 0.34를 사용하며, 그림자 프록시는 같은 가닥 구조에 불투명 재질을 사용한다.

목은 기준 자세의 칼라 상단에서 턱밑까지 7.2cm인 구간을 3.6cm로 압축했다. 머리와 헤어는 함께 3.6cm 내려 얼굴 비율과 헤어의 착용 위치를 유지했다. 기존 본과 소켓의 바인드를 사용한다.

전완 스캐너, 등 계측팩, 허리 공구 케이스는 `Ria_Equipment` 1024×1024 PBR 아틀라스를 공유한다. BaseColor는 도장 금속, 폴리머, 직조 스트랩을 구분하고 Normal과 ORM은 체결 홈·통풍구·마모와 소재별 반사를 표현한다. 스캐너의 파형과 계측팩 상태등은 Emissive에 들어 있다. 장비별 UV를 기존 장착 메시 안에 배치했다. [부착물 확대](../Archive/ReferenceMedia/Preview/Prototypes/Ria_Engineer_Prototype_Equipment.png)

기존 프로젝트의 Mixamo 22본과 동일한 본 순서·부모·역바인드를 사용했다. 공용 Idle, Walk의 네 구간, Run 한 구간에서 발목 접합을 검수했다. 시제품은 보관 경로에서 검토할 수 있다. [Blender](../Archive/RetiredModels/Source/Prototypes/Ria_Engineer_Prototype.blend) · [전후 비교](../Archive/ReferenceMedia/Preview/Prototypes/Ria_Engineer_Prototype_Comparison.png) · [디테일](../Archive/ReferenceMedia/Preview/Prototypes/Ria_Engineer_Prototype_Details.png) · [후면 착용](../Archive/ReferenceMedia/Preview/Prototypes/Ria_Engineer_Prototype_Assembly.png) · [조립 명세](../Archive/RetiredModels/Export/Prototypes/LegacyPolish/Ria_Engineer_Prototype/assembly.json)

## 민간용 쿠페

유선형 차체와 캐노피를 맞물리게 설계했다. 반투명 캐노피 아래에 2인석과 계기판 공간을 만들고, 후방 해치·포드·추진기에는 정비가 필요한 접합면과 단단한 테두리를 남겼다. 양쪽 부상 포드는 지지부로 차체에 이어지며 후방 노즐은 오목하게 성형했다. 기존 16본과 운전석·동승석 소켓을 유지했다. 기존 `Canopy_Open`으로 캐노피 개방을 확인했다. [Blender](../Source/Prototypes/Coupe_Prototype.blend) · [전후 비교](../Archive/ReferenceMedia/Preview/Prototypes/Coupe_Prototype_Comparison.png) · [캐노피 개방](../Archive/ReferenceMedia/Preview/Prototypes/Coupe_Prototype_Assembly.png) · [조립 명세](../Export/Prototypes/LegacyPolish/Coupe_Prototype/assembly.json)

## 차량·비행체 8종

쿠페의 상부 곡면, 단단한 벨트라인과 하부 보호면, 프레임에 맞물린 유리, 지지대와 내부가 보이는 추진기 구조를 확장했다. 지상 차량은 부상 포드를 차체 실에 연결했다. 비행체는 날개와 지지대에 분절형 유도 부상 링을 결합했다. 기본형과 기존 변형의 이름, 파츠 슬롯, 16본 차량 리그와 17본 비행체 리그의 계층·역바인드를 보존했다.

| 기종 | 형태 및 용도 | 기본형 LOD0 / LOD1 / LOD2 / 그림자 |
|---|---|---:|
| Shuttle | 앞 운전석과 뒤 승객 캐빈, 양측 부상 포드 | 3,272 / 2,320 / 1,476 / 1,428 |
| Hauler | 높고 넓은 적재 모듈과 낮은 측면 레일 | 2,942 / 2,140 / 1,420 / 1,372 |
| Patrol | 낮은 노즈, 보호 벨트, 순찰등 마운트 | 2,846 / 2,072 / 1,408 / 1,360 |
| JetBike | 안장이 드러나는 좁은 차체, 소형 바람막이와 발판 | 2,706 / 2,054 / 1,406 / 1,358 |
| Kite Courier | 가는 압력 동체, 후퇴익, 화물 모듈 | 3,086 / 1,820 / 1,248 / 1,208 |
| Manta AirTaxi | 전후 캐빈과 네 개의 외측 부상 링 | 4,352 / 2,364 / 1,552 / 1,512 |
| Mule Skycrane | 하부 화물 공간, 외측 붐과 지지부 | 4,306 / 2,408 / 1,664 / 1,624 |
| Warden Survey | 접지 스키드, 전방 센서와 슬림 압력 동체 | 3,006 / 1,756 / 1,240 / 1,200 |

[지상 차량 Blender](../Source/Prototypes/Vehicles_Coupe_Design_V4.blend) · [차량 미리보기](../Archive/ReferenceMedia/Preview/Prototypes/Fleet_Vehicles.png) · [비행체 Blender](../Source/Prototypes/Aircraft_Coupe_Design_V4.blend) · [비행체 미리보기](../Archive/ReferenceMedia/Preview/Prototypes/Fleet_Aircraft.png) · [FleetV4 GLB](../Export/FleetV4)

각 Blender 파일의 기종별 장면에서 `Editable design`, `LOD0`~`LOD2`, `ShadowProxy` 컬렉션을 열 수 있다. 각 컬렉션에는 `Standard`와 `Variant` 조립이 있다. 각 기종의 `assembly.json`은 실제 GLB 경로와 파츠별 상한, 삼각형 수, 연결할 기존 모션 파일을 기록한다. 게임 팩 등록과 실제 탑승·충돌 검수는 별도 통합 단계다.

## 기존 인물 8종 고도화

`Export/Characters`의 리아 외 인물 8종에 짧은 목과 턱·칼라 접합, 의복 재단선과 UV 구역, 섹션형 헤어, 장비별 PBR을 적용했다. 짧아진 목의 양은 얼굴과 칼라의 높이에 맞춰 인물별로 조정했다. 가슴·허리·사지의 두께와 헤어 실루엣도 각 역할에 맞췄다. 네 손가락이 함께 움직이는 작업 장갑과 부츠 속으로 들어가는 바짓단을 사용했다. 밀폐형 헬멧 장착형은 헬멧 실루엣과 가시 장비에 헤어 예산을 배분했다.

의상은 공용 아틀라스 두 장에 인물별 재단과 패턴을 담았다. 탐사·경비·중장갑·채굴·비행용 바지는 용도별 보강과 주머니·반사띠를 두고, 의료·일상·연구용 바지는 무릎을 부드러운 원단으로 이었다. 신발은 역할별로 앞코 폭·길이, 밑창 두께, 발목 단면을 조정했다. 장갑은 엄지와 합쳐진 네 손가락의 외곽이 각각 읽히는 연속 메시다. 모든 납품 재질에서 BaseColor·Normal·ORM을 연결했고, 화면과 표시등의 Emissive를 유지했다. 맵 크기는 최대 1024×1024다.

헤어는 탐사가의 옆으로 높은 가르마, 마라의 뒤로 모은 묶음, 카인의 짧은 크롭, 채굴 안전모 아래 짧은 헤어를 유지했다. 일상 인물에 턱선 단발을, 연구원에 가슴까지 흐르는 장발을 추가했다. 기존 컬과 겹단발은 Blender의 대체 헤어 컬렉션에서 선택할 수 있다. 장발 끝은 머리와 목에서 가슴 본으로 점진적으로 묶었다.

중장갑·조종 헬멧과 연구 바이저는 스킨과 머리 본을 공유하는 골격·투명 렌즈 메시로 조립했다. 렌즈는 실링 안쪽에 들어가며 GLB의 PBR 알파는 `BLEND`다. 등 팩, 하드 케이스, 계측기 외장은 접촉면에 맞춘 단면 로프트로 제작했다.

마라의 의료 코트와 연구원의 탐사용 코트는 허리 엣지에서 몸판과 자락이 이어지는 단일 외피다. 전용 아틀라스는 허리에 가로 밑단선을 두지 않는다. 앞여밈과 하부 뒤트임을 두었고, 자락은 바지 표면에서 읽은 웨이트를 허벅지 좌우에 맞춰 적용했다. 코트에 완전히 덮이는 속옷과 바지 면은 레이어 조립에서 제거했다. 두 인물 모두 Blender에서 완전한 상의·하의 조합을 대체 컬렉션으로 선택할 수 있다.

| 인물 | 역할별 특징 | LOD0 / LOD1 / LOD2 / 그림자 |
|---|---|---:|
| Explorer | 탐사 상의, 흉부 항법 콘솔과 이중 생명유지 탱크 | 6,496 / 4,093 / 1,982 / 1,773 |
| Mara | 의료 코트, 묶은 머리와 구조 팩 | 6,887 / 4,153 / 1,826 / 1,576 |
| Kain | 짧은 머리, 흉판과 전술 어깨 보호대 | 6,244 / 3,887 / 1,898 / 1,673 |
| Civilian | 턱선 단발, 일상복과 직물 배낭 | 6,008 / 3,701 / 1,782 / 1,573 |
| Heavy Combat | 각진 헬멧 골격과 투명 렌즈, 어깨 보호구와 반응로 | 6,338 / 4,025 / 1,890 / 1,643 |
| Miner | 작업등이 달린 보호모, 분리형 필터와 보강 하의 | 6,618 / 4,107 / 1,982 / 1,759 |
| Pilot | 넓은 바이저, 귀컵과 붐 마이크, 소형 생명유지 장비 | 6,126 / 3,841 / 1,816 / 1,583 |
| Survey Researcher | 탐사 코트, 장발, 관측 바이저와 시료 랙 | 6,799 / 4,003 / 1,735 / 1,521 |

각 인물의 23본 `HUMAN_7H` 계층과 역바인드를 보존했다. 기존 98개 클립의 파일 경로는 인물별 `assembly.json`에 기록했다. Blender에서 GLB 32개를 다시 가져와 PBR·UV·삼각형 수를 검사하고, 모든 코트 LOD에서 몸판과 자락이 같은 메시 성분에 속함을 확인했다.

두 코트의 LOD0은 기준 자세와 기존 98개 클립의 각 다섯 시점에서 검사했다. 기준 자세와 대기·걷기 표본에서는 코트와 속의복의 삼각형 교차가 검출되지 않았다. 달리기·전력 질주 중에는 바지, 정지 조준·전방 조준 이동 중에는 안쪽 상의와 교차하는 자세가 남아 있다. 검사는 메시 교차를 기준으로 하며, 게임에서 겹침이 실제로 화면에 드러나는지는 통합 시 확인해야 한다. [8종 미리보기](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_V4.png) · [렌즈·헤어·코트 확대](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_V4_Details.png) · [Blender 원본](../Source/Prototypes/Character_Roster_V4.blend) · [GLB와 조립 명세](../Export/CharacterRosterV4)

### 두상 형상과 체형별 변형

첨부 남성 도면의 정면·측면·아래에서 본 윤곽을 참고했다. 이마와 후두부의 폭과 깊이, 눈썹뼈와 눈두덩이, 콧대와 콧방울, 광대, 귀 밑 턱각, 귓바퀴와 귓불, 턱 아래에서 목으로 이어지는 부분을 새 단면으로 제작했다. 근거리 모델은 귓바퀴와 패인 귓속을 머리 표면에 직접 연결한다. 그림자 프록시에서는 귓바퀴 돌출만 남겼다. [두개안면 기준점](https://pmc.ncbi.nlm.nih.gov/articles/PMC2778021/) · [코와 인중의 기준점](https://pubmed.ncbi.nlm.nih.gov/19152422/)

남성형·여성형의 기본 얼굴 구조와 볼살·턱밑 연부조직의 양을 따로 조정했다. 파일럿·마라·민간인은 여성형의 마른·보통·볼살이 많은 체형이다. 카인·연구원·채굴자는 대응하는 남성형이며, 탐사자와 중장갑은 턱과 목의 비율을 별도로 잡았다. `assembly.json`의 `head_form`은 형상 프리셋을, `face_style`은 별도로 교체 가능한 텍스처를 가리킨다. [두상 8종 정면·¾·측면](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Head_Study.png) · [수정 전후 및 동일 반실사 텍스처 비교](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Head_Comparison.png) · [성인 얼굴의 부위별 형상 연구](https://pmc.ncbi.nlm.nih.gov/articles/PMC9529307/) · [체형과 얼굴 연부조직 연구](https://pubmed.ncbi.nlm.nih.gov/29235090/)

각 두상의 두피에 헤어 카드를 다시 맞췄다. 채굴 안전모 아래쪽에 착용 공간을 마련하고 연구 바이저 지지부와 파일럿 헬멧의 이어컵 안쪽을 관자놀이에 맞췄다. 새 머리와 목은 기존 머리·목·가슴 본을 사용한다. GLB 32개에서 머리와 목이 하나의 닫힌 표면인지 검사했다. LOD0 기준 자세에서는 두 헬멧, 연구 바이저, 채굴 안전모와 머리 사이에 메시 교차가 검출되지 않았다.

앞선 실루엣 수정에서는 광대 돌출과 폭을 줄이고 볼에서 턱으로 내려가는 폭의 변화를 완만하게 이었다. 눈썹뼈와 이마 아래를 전방으로 약 7~9mm, 후두부는 뒤로 약 5mm 조정했다. 각 인물의 코끝과 입술이 맞닿는 점을 기준으로 턱끝을 뒤로 옮겼다. [정면·측면 수정 전후](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Profile_Refinement.png)

이마 위쪽과 정수리 사이의 단면에 볼륨을 더했다. 턱끝은 후퇴 전과 후퇴 후의 중간 위치로 조정했다. 턱 아래에서 앞목까지 낮게 내려오던 면을 깎고, 아래턱뼈를 따라 이어지는 면과 목이 들어가는 지점을 구분했다. [정수리·턱밑 수정 전후](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Crown_Jaw_Refinement.png)

턱끝은 이후 8종 모두 10.5mm 낮췄다. LOD0의 중앙 단면에서 입술이 맞닿는 선과 턱끝 간 높이 차이는 27.1mm다. 내려간 턱끝과 목 사이에는 아래턱선을 따라 올라가는 면을 이었다. [턱과 소매 수정 전후](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Chin_Coat_Refinement.png)

후속 측면 도면에 맞춰 콧대를 따라 코끝으로 내려오는 면과 콧밑에서 인중으로 꺾이는 부분을 조형했다. 입술 메시에는 하나의 완만한 돌출을 사용한다. 턱끝을 직전 높이에서 4.5mm 더 낮췄고, 이마에서 정수리로 갈수록 두개골 상부의 단면을 최대 7mm 뒤로 옮겼다. [측면 도면 반영 전후](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Drawing_Profile.png)

연구자 코트에서 허리를 자를 때 손목 가까이의 소매까지 잘려 소매 절단면이 자락에 이어지는 문제를 수정했다. 마라의 코트에도 같은 수정을 적용했다. 두 코트의 모든 LOD와 그림자용 메시에서 허리 아래의 소매에 다리 가중치가 묶인 연결이 사라졌고, 소매가 손목까지 이어졌다. 연구자 LOD0과 LOD2를 각각 기존 98개 클립의 다섯 시점과 기준 자세에서 검사했다. 대기·걷기·달리기 표본에서는 소매와 바지의 교차가 검출되지 않았다. 재장전과 기상 동작에서는 LOD0과 LOD2 각각 491개 표본 중 6개에서 소매와 바지의 교차가 남았고, 코트 하단과 바지의 교차는 각각 58개와 52개에서 검출됐다.

### 신발·헬멧 형상과 얼굴 텍스처

신발 8종은 용도별로 앞코의 비대칭, 발볼과 뒤꿈치 폭, 아치·밑창의 단차, 발목 입구 높이를 조형했다. 탐사용은 올라간 앞코와 굴곡 있는 트레드, 의료용은 둥근 앞코와 앞쪽 지퍼, 경비용은 올린 커프와 발목 고정 띠, 민간용은 낮은 커프와 얇은 층간창을 쓴다. 전투화는 넓고 각진 보호 앞코, 채굴화는 깊은 뒷굽과 큰 접지 돌기, 파일럿용은 페달에 걸리는 돌출을 줄인 얇은 밑창, 연구원용은 낮은 발목과 짧은 앞코 보강을 사용한다. 각 신발은 해당 발·정강이 본에 묶였고 바짓단은 신발 입구 안쪽으로 맞췄다. 등반용 앞코·밑창과 구조용 앞코·지퍼는 제품 사진을 참고했다. [신발 8종 확대](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Footwear.png) · [La Sportiva TX4](https://www.lasportiva.com/en/shoes-approach-tx4-man-zfas017-outlet) · [HAIX Airpower](https://www.haixusa.com/airpower-series-footwear)

중장갑과 파일럿 헬멧의 단면은 각 캐릭터의 이마·광대·귀·턱 위치에 맞췄다. 중장갑은 꺾인 이마 판과 두꺼운 턱 밴드·볼 보호판을 사용한다. 파일럿은 열린 턱 구조, 귀까지 감싸는 넓은 투명 바이저, 양쪽 통신 귀컵과 붐 마이크, 이마 마운트를 갖췄다. 각 렌즈와 골격은 `head` 본에 함께 결합한다. 트랙형 바이저와 통신 장치는 실물 항공 헬멧의 배치를 참고했다. [헬멧 정면·측면](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Helmets.png) · [Gentex 트랙형 바이저](https://shop.gentexcorp.com/gentex-tracked-visors/) · [Gentex HGU-56/P](https://www.gentexcorp.com/news/gentex-awarded-contract-for-hgu-56p-rotary-wing-helmet/)

얼굴 12종의 BaseColor·Normal·ORM을 1024×1024 PBR 아틀라스 세 세트에 담았다. 눈꺼풀은 안쪽 눈구석과 바깥 눈꼬리 사이에서 위·아래 곡선을 따로 그렸다. 눈썹은 앞머리 높이·정점·꼬리·두께와 털 결을, 코는 콧방울과 콧구멍 윤곽을, 입술은 양쪽 입꼬리·윗입술 중앙의 굴곡·아랫입술 볼륨을 프리셋마다 조정했다. [눈꺼풀 구조](https://www.ncbi.nlm.nih.gov/books/NBK482428/) · [코 구조](https://elementsofmorphology.nih.gov/anatomy-nose.shtml) · [입술 구조](https://my.clevelandclinic.org/health/body/lip-anatomy)

정면 UV는 코의 돌출 깊이에 따른 가로 늘어남을 줄이고 광대부터 귀·뒤통수까지 이어진다. 목 길이 압축은 눈·입 위치를 유지하도록 역보정했다. 재질과 노멀맵을 분리한 렌더에서 코밑의 뾰족한 음영이 메시에서도 발생함을 확인했다. 가까운 LOD의 코끝과 인중 사이 면을 보강했고, 곡면에 맞춘 정점 법선과 피부색을 적용했다. 눈 아래의 넓은 어두운 색 띠를 걷어내고 눈꺼풀과 눈물선에 필요한 색만 남겼다. [음영 수정 전후](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Face_Shading.png)

Blender 원본에 12종 재질을 보관하며 `assembly.json`의 `face_style`에서 각 인물의 기본 프리셋을 확인할 수 있다. `roster_face_layout.py`에서 프리셋별 윤곽과 타일을 정의하고 `swap_face_style`에서 기존 머리 메시의 타일과 재질을 함께 교체한다. 비교 렌더 상단 12장은 동일한 메시·카메라·조명을 사용했고, 하단 두 장은 같은 프리셋을 마라와 탐사자에 각각 적용한 것이다. [얼굴 비교 렌더](../Archive/ReferenceMedia/Preview/Prototypes/Character_Roster_Face_Study.png)

기존 얼굴 12종은 입꼬리 사이의 텍스처 폭을 이전 값의 85%로 조정했다. 이미지 생성으로 만든 얼굴 한 종은 민간인 LOD0의 정면 UV에 눈·썹·코·입·턱 기준점을 맞춰 투영했다. 사진의 완만한 명암을 줄이고 얼굴 바깥쪽을 피부색으로 연결했다. 모델에 적용한 BaseColor는 1024×1024이며, 테스트 Blender 파일에는 스튜디오와 리깅된 LOD0 장면이 들어 있다. [정면·¾ 비교](../Archive/ReferenceMedia/Reference/Test/Generated_Face_Projection/Generated_Face_Comparison.png) · [테스트 Blender](../Archive/ReferenceMedia/Reference/Test/Generated_Face_Projection/Generated_Face_Projection.blend)

테스트에는 기본 이미지 생성 도구로 아래 프롬프트를 사용했다.

> Generate ONE photorealistic identity reference for a 3D video game head texture, one fictional adult woman in her early thirties. Exact straight-on orthographic-style front headshot, camera level with the pupil centers, facial midline straight vertical, both ears shown equally, neutral closed relaxed lips, eyes looking straight at lens. Dark brown eyes, gently asymmetric natural eyebrow hair, softly defined short nose with visible alar wings, moderate cheekbones, compact mouth width with believable vermilion and relaxed corners, medium warm beige skin with subtle pores and four or five faint freckles. Hair completely pulled back away from forehead, temples, ears and face. Top of scalp through lower neck visible with comfortable margins, centered square crop. Flat diffuse cross-polarized studio capture for base color: broad frontal light, even illumination, near-zero specular, neutral exposure, no directional or deep shadows under the nose or eyes, no ambient-occlusion patches baked into skin. Plain medium gray background. No jewelry, no makeup, no costume elements, no markings, no writing, no watermark, no grids or extra views. High resolution natural human anatomy and facial detail.

LOD0 GLB를 재가져온 기준 자세에서 두 헬멧의 골격·렌즈와 머리 메시 간 교차가 검출되지 않았다. 신발과 바지는 대기·걷기·달리기에서 각각 한 자세를 검사했다. 경비용과 중장갑용의 발목 입구 가까이에서는 일부 삼각형 교차가 남아 있다.

### 데포르메 얼굴 투영 테스트

앞서 생성한 얼굴을 참고해 눈꺼풀과 눈썹 윤곽을 또렷하게 하고 피부의 모공과 반사를 줄인 안을 제작했다. 민간인 LOD0에 눈·썹·코·입·턱 기준점을 다시 맞췄다. 관자놀이와 턱 가장자리에는 주변 피부색을 섞었다. 정면과 ¾ 비교는 실사 테스트와 동일한 메시·조명·카메라를 사용했다. 적용 텍스처는 1024×1024이며, 테스트 파일에는 리깅된 LOD0와 스튜디오 장면이 들어 있다. [비교 렌더](../Archive/ReferenceMedia/Reference/Test/Stylized_Face_Projection/Stylized_Face_Comparison.png) · [테스트 Blender](../Archive/ReferenceMedia/Reference/Test/Stylized_Face_Projection/Stylized_Face_Projection.blend)

이미지 생성 프롬프트

> Edit image 1 into a single stylized face COLOR TEXTURE reference for the science-fiction frontier game shown in image 2. Image 1 is the actual edit target and registration guide. Image 2 is reference for the existing low-poly game's restrained hand-painted finish only, not for framing or layout. Preserve the identity, exact square crop, straight-on camera, even head orientation, skin tone, symmetry of pose, visible ears and pulled-back hair of image 1. Keep centers of the eyes and brows, nose tip, nostrils, mouth corners, and chin in virtually the same pixel locations so this can be UV-mapped. Use moderate semi-realistic Western game stylization: make the existing eyelid silhouettes slightly clearer and cleaner, sharpen the upper-lid gesture and taper, keep the iris naturally sized but slightly more legible, group eyebrow hair into calm tapered forms, simplify rounded cheek and nose planes, keep a compact narrow neutral closed mouth with a defined but subdued Cupid bow. Keep a few restrained freckles. Replace microscopic pores, individual lashes and strong photoreal detail with soft deliberate paint transitions and readable forms suited to a low-poly hand-painted PBR character. Use muted warm tan and rose-tan values, very evenly lit matte base color, a neutral light gray background, no gray tear troughs or dark triangle below the nose, no glam makeup, no high shine, no cel edges, no doll or anime exaggeration. Keep nose shading gentle but maintain anatomy. Output one full bleed square frontal face image, no layout, letters, watermarks, swatches, border, extra portrait, or extra angle.

### 반실사 일러스트 얼굴 투영 테스트

직전 데포르메 얼굴을 바탕으로 눈매를 조금 더 넓히고 눈썹과 윗눈꺼풀을 큰 형태로 묶었다. 광대·콧등·턱은 모공 대신 넓은 붓 터치와 명암으로 표현했다. 민간인 LOD0에 눈꼬리·코·입술 기준점을 다시 맞췄고, 기존 테스트와 같은 카메라와 조명으로 정면·¾을 비교했다. 1024×1024 PBR 맵은 테스트 Blender에 패킹했다. [비교 렌더](../Archive/ReferenceMedia/Reference/Test/Illustrated_Face_Projection/Illustrated_Face_Comparison.png) · [테스트 Blender](../Archive/ReferenceMedia/Reference/Test/Illustrated_Face_Projection/Illustrated_Face_Projection.blend)

생성 프롬프트

> Redraw this fictional adult woman as a clearly semi-realistic, hand-painted illustration for a grounded science-fiction frontier game's low-poly character face texture. Make the new drawing visibly more stylized than the input and use deliberate artistic shape design: moderately enlarged almond-shaped eyes with clear swept outer corners and one clean upper-lid gesture, simplified warm brown irises with one graphic catchlight, broad tapered brow shapes with only a few grouped brush strokes, simplified bridge and compact rounded nose tip with softly indicated nostrils, and a small relaxed closed mouth with a crisp but subtle Cupid's bow. Translate forehead, cheekbones, nose sides and chin into broad readable matte planes with visible soft-edged gouache-like brushwork, muted peach and clay undertones, and virtually no pores or photographic skin detail. Clearly read as a painted game illustration at thumbnail size. Keep an adult, grounded anatomical impression; avoid anime, chibi, doll features, black outlines, cosmetics and hard cel shading. Keep her identity, straight-on eye-level orthographic pose, vertical facial axis, pulled-back hair, both visible ears, matching centered square crop, subdued gray backdrop and approximately aligned eye centers, nose tip, mouth and chin positions for UV projection. Even neutral diffuse light suitable for PBR base color, use gentle warm occlusion only in the creases, no baked-in harsh shadows below eyes, nose or chin and no high-gloss shine. Produce one single head-and-neck image only, no other angles, text, panels, border or watermark.
