# 카툰 얼굴 텍스처 적용

카툰 시안 12종을 Character Roster V4의 기존 두상 8종에 적용한 Blender 검토 파일이다. 장면 목록에서 시안을 선택하고 `front`, `quarter`, `profile` 카메라로 확인할 수 있다. 각 장면에 LOD0·LOD1·LOD2·ShadowProxy 두상 컬렉션이 있으며 기본으로 LOD0를 표시한다.

- [Blender 검토 파일](Cartoon_Face_Projection.blend)
- [정면·¾ 렌더 비교](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Comparison.png)
- [여성형 광대 아래 볼륨 ¾ 수정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Submalar_Comparison.png)
- [여성형 볼살 적음·하트형 볼륨 수정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Cheek_Fill_Comparison.png)
- [정면 도안 기준 얼굴 폭 보정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Width_Comparison.png)
- [제공된 정면 도안과 두상 수정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Frontal_Drawing_Comparison.png)
- [코밑과 여성형 턱선 보정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Nose_Jaw_Comparison.png)
- [정수리·턱끝·목 실루엣 보정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Silhouette_Comparison.png)
- [보통 체형 비율·후두부 보정 전후](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Proportion_Comparison.png)
- [눈매 확대 비교](../../../Archive/ReferenceMedia/Reference/Test/Cartoon_Face_Projection/Cartoon_Face_Eye_Comparison.png)
- [시안·두상·아틀라스 타일 연결표](face_styles.json)
- [정면 일러스트 원본](../../../Archive/ReferenceMedia/Reference/CartoonFaceIllustrationsV3/README.md)

눈·눈썹·코·입술을 기존 `Portrait UV` 기준점에 맞췄다. 관자놀이, 귀, 정수리, 후두부와 목은 시안 피부색을 샘플링해 이어 그렸다. 코 아래는 메시의 음영과 일러스트 외곽선이 겹쳐 짙어지는 부분을 완화했다. 두상 토폴로지, UV, 스킨 웨이트, HUMAN_7H 본을 유지한다. 같은 두상에 여러 시안을 적용하는 경우 메시를 공유하고 오브젝트 재질 슬롯에서 시안을 선택한다.

눈매 보정에서는 12종의 눈 안쪽·바깥쪽 모서리, 홍채 중심, 위·아래 눈꺼풀, 눈썹의 시작·정점·끝을 두상 표면 좌표로 다시 맞췄다. 정면 기준으로 여성 하트형의 눈꼬리 각도는 원본 약 +7°에 대해 기존 +1°에서 보정 후 +7°로 돌아왔다. 남성 둥근형은 원본 약 +4°에 대해 기존 −1°에서 보정 후 +4°로 맞췄다. 각도는 시안과 두상의 투영 기준점에서 비교했으며 렌더는 정면과 ¾에서 확인했다.

이목구비는 귀를 제외한 각 높이의 얼굴 폭을 기준으로 12종을 대조했다. 보통 체형 두상의 볼 옆면을 한쪽당 최대 약 3 mm 안으로 다듬고, 눈 바깥쪽 사이 거리와 콧방울·입 너비는 UV 투영으로 보정했다. 남성 보통형의 입 너비는 정면 기준 얼굴 폭의 약 34%에서 44%로 조정했다. 후두부 하단과 목 사이의 최대 돌출 구간은 뒤쪽 깊이를 약 11 mm 줄여 곡면을 연결했다. 두상 8종의 모든 검토 LOD와 [두상 제작 코드](../../../Tools/roster_head_forms.py)에 반영했다.

이후 실루엣을 추가 보정했다. 보통 체형의 상부 두개골과 아래턱 폭을 정면 시안 비율에 맞춰 더 줄이고, 정수리 정점과 그 아래 단면 사이를 둥글게 연결했다. 턱끝은 피팅된 두상에서 약 6 mm 내렸다. 입과 목에 가까워질수록 변형을 줄여 턱선이 이어지게 했다. 귀 뒤에서 목으로 이어지는 최대 돌출 구간은 직전 버전에서 약 3 mm 더 안으로 옮겼다. 갱신한 12개 장면에서 이목구비 투영을 다시 맞췄다.

코끝에서 콧구멍 안쪽으로 들어가는 굴곡을 유지하고, 그 아래에서 윗입술로 이어지는 중심부의 패임만 완화했다. 여성형 두상은 아래턱 양옆을 안으로 다듬고 턱끝으로 이어지는 양쪽 굴곡을 둥글게 풀었다. 남녀 보통형의 측면과 여성 보통형의 정면에서 보정 전후를 확인했다.

사용자가 제공한 남녀 정면 편집본에 두 렌더의 눈 높이와 간격을 맞춰 아래 얼굴을 비교했다. 여성형은 아래턱과 윗목의 폭을 좁히고, 턱끝 중앙을 둥글게 내렸다. 남성형은 아래턱 중앙의 폭을 늘리고 턱끝 아래선을 넓고 완만하게 이어지도록 조정했다. 도안의 좌우 비대칭은 양쪽에 대칭인 굴곡으로 해석했다. 보정한 두상에 시안 12종을 다시 투영했다.

정면 도안과 눈높이·동공 간격을 맞춘 뒤 귀 아래 볼 폭을 대조했다. 보통 체형의 해당 위치에서 여성형은 최대 약 7%, 남성형은 약 2% 줄였다. 아래턱과 관자놀이 쪽으로 갈수록 편차만큼 변형을 줄였고, 기존 이목구비 크기와 간격을 기준으로 UV 투영을 다시 맞췄다.

나머지 두상 6종은 역할과 체형에 맞춰 볼과 아래턱을 개별로 보정했다. 파일럿과 경비병은 광대 아래 볼륨을 줄였고, 민간인과 광부는 볼살을 앞쪽에 남기면서 아래턱의 바깥 모서리를 정리했다. 탐험가와 헤비컴뱃은 아래턱 폭과 볼의 전이를 따로 맞췄다. 최종 12종의 정면·¾·측면과 하위 LOD 렌더를 확인했다. 48개 시안·LOD 조합에서 패킹된 BaseColor·Normal·ORM, 아틀라스 타일과 패딩, 23본 스킨을 검사했고, 검증용 GLB로 내보냈다가 다시 가져와 재질과 메시를 확인했다.

여성형 볼살 적음과 하트형의 공용 두상에 볼륨을 다시 조정했다. 광대 아래의 볼을 양옆과 앞쪽으로 소폭 채워 정면에서 볼에서 턱으로 이어지는 폭의 변화가 완만하게 보이도록 했다. 두 시안의 정면·¾ 렌더와 LOD별 텍스처를 다시 검수했다.

¾에서 광대 아래가 꺼져 보이던 파일럿과 메딕 여성형 두상은 볼 앞쪽 깊이를 약 1.5~1.8 mm 보강했다. 적용 시안은 여성형 볼살 적음·보통·하트형·사각형이다. 볼의 양옆 폭과 턱끝은 기존 비율을 유지하도록 변형을 제한했다.

아틀라스는 1024×1024다. BaseColor는 sRGB 3장으로, 각 장에는 512×512 타일 4개가 들어간다. Normal과 ORM은 공용 Non-Color 맵이며 ORM의 R/G/B는 각각 AO, Roughness, Metallic이다. 각 타일은 9픽셀 패딩을 포함한다. 타일 0~3은 Blender UV 원점 기준 좌하단, 우하단, 좌상단, 우상단 순서다. Blender 파일에 이미지 5장을 패킹했다.

Blender 파일에는 이목구비 투영과 두상 실루엣 보정이 함께 들어 있다. 시안별 얼굴형은 배정된 두상 메시와 텍스처의 조합으로 표현한다.
