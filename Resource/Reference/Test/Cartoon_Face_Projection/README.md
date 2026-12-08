# 카툰 얼굴 텍스처 적용

카툰 시안 12종을 Character Roster V4의 기존 두상 8종에 적용한 Blender 검토 파일이다. 장면 목록에서 시안을 선택하고 `front`, `quarter`, `profile` 카메라로 확인할 수 있다. 각 장면에 LOD0·LOD1·LOD2·ShadowProxy 두상 컬렉션이 있으며 기본으로 LOD0를 표시한다.

- [Blender 검토 파일](Cartoon_Face_Projection.blend)
- [정면·¾ 렌더 비교](Cartoon_Face_Comparison.png)
- [시안·두상·아틀라스 타일 연결표](face_styles.json)
- [정면 일러스트 원본](../../CartoonFaceIllustrationsV3/README.md)

눈·눈썹·코·입술을 기존 `Portrait UV` 기준점에 맞췄다. 관자놀이, 귀, 정수리, 후두부와 목은 시안 피부색을 샘플링해 이어 그렸다. 코 아래는 메시의 음영과 일러스트 외곽선이 겹쳐 짙어지는 부분을 완화했다. 두상 토폴로지, UV, 스킨 웨이트, HUMAN_7H 본을 유지한다. 같은 두상에 여러 시안을 적용하는 경우 메시를 공유하고 오브젝트 재질 슬롯에서 시안을 선택한다.

아틀라스는 1024×1024다. BaseColor는 sRGB 3장으로, 각 장에는 512×512 타일 4개가 들어간다. Normal과 ORM은 공용 Non-Color 맵이며 ORM의 R/G/B는 각각 AO, Roughness, Metallic이다. 각 타일은 9픽셀 패딩을 포함한다. 타일 0~3은 Blender UV 원점 기준 좌하단, 우하단, 좌상단, 우상단 순서다. Blender 파일에 이미지 5장을 패킹했다.

기존 두상의 실루엣으로 시안을 검토하는 파일이다. 얼굴형 시안마다 코의 돌출이나 턱뼈 실루엣을 새로 조형하는 작업은 별도다.
