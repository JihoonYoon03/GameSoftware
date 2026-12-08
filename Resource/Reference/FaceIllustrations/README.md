# 얼굴 텍스처용 정면 일러스트

기존 반실사 얼굴을 구도와 채색 기준으로 사용해 정면 얼굴 6종을 만들었습니다. 이전 일러스트보다 눈의 가로·세로 크기를 약 5% 줄이는 것을 생성 기준으로 삼았습니다. 각 PNG는 이후 얼굴 UV에 투영할 수 있는 1024×1024 sRGB 원본입니다.

## 원본

- 여성형 · 마른형 [Face_Female_Lean.png](Face_Female_Lean.png)
- 여성형 · 보통형 [Face_Female_Medium.png](Face_Female_Medium.png)
- 여성형 · 볼살형 [Face_Female_Full.png](Face_Female_Full.png)
- 남성형 · 마른형 [Face_Male_Lean.png](Face_Male_Lean.png)
- 남성형 · 보통형 [Face_Male_Medium.png](Face_Male_Medium.png)
- 남성형 · 볼살형 [Face_Male_Full.png](Face_Male_Full.png)

## 생성 프롬프트

내장 이미지 생성 도구 사용.
구도와 화풍 기준 이미지 [Illustrated_Face_Source.png](../Test/Illustrated_Face_Projection/Illustrated_Face_Source.png).

공통 프롬프트

~~~text
Create a single square original face illustration for the albedo texture of a fictional adult 3D game character. Use the attached prior illustration only as the existing visual direction and as a framing, landmark, and scale guide. Paint a clearly different identity. At comparable head size reduce the overall visible eye size by approximately 5% compared with the reference: slightly tighten both the opening width and height symmetrically and retain the position of each pupil, normal eyelid anatomy, and the spacing between the eyes. The eyes are adult, natural in proportion, and expressive through canthus angle, brows, and lid shape. Push the rendering toward a hand-painted semi-realistic game illustration with slightly more stylized anatomy, designed cheek and temple planes, selective clean edges at the features, visible but restrained painterly transitions, elegant shape language, warm/cool local skin-color shifts and simplified broad matte brush shapes. Maintain anatomical eyelids, lips, nose bridge and nostrils, and believable adult ears and jaw. Avoid vector-like shapes, mechanically uniform eyebrows, anime proportions, photoreal pores, airbrushed doll skin, and heavy outlines. Straight-on orthographic-like face projection, camera at mid-eye height, neutral gaze directly forward and closed relaxed compact-width lips. Centered symmetrical pose, no head tilt or perspective distortion, both ears fully visible, hair swept tight back from the forehead, no hair or accessories across the facial skin. Include the entire scalp, ears, chin and upper neck with modest margin, neutral solid medium gray background. Frame close to the supplied original at a similar face scale. Even softly diffused front light, texture-ready albedo appearance with softly painted anatomical accents, avoid cool gray shadow spots below the nose and eyes, strong ambient occlusion, specular highlights, shadows and rim light. One head only, no outfit, makeup, text, labels, or watermark.
~~~

얼굴별 추가 문장

- **여성형 · 마른형** — Identity and morphology: Woman with lean facial morphology, narrower lower cheeks, tapered jaw, warm ivory skin, a slender straight bridge, alert chestnut almond eyes, fine softly angled brows and a compact mouth.
- **여성형 · 보통형** — Identity and morphology: Woman with medium facial morphology, muted olive-beige skin, balanced oval cheeks, lightly hooded hazel eyes, straighter medium-weight brows, a low rounded nose tip and a subtle fuller lower lip.
- **여성형 · 볼살형** — Identity and morphology: Woman with full facial morphology, deep rich warm brown skin, full round cheeks and softened mandibular transition, a short broad bridge, gently upturned dark eyes, softly arched brows and full compact lips.
- **남성형 · 마른형** — Identity and morphology: Man with lean facial morphology, medium olive-tan skin, a narrow cheek plane and angular mandibular corner, a long straight bridge, low strong brows, dark narrower eyes and slim neutral lips. Clean-shaven.
- **남성형 · 보통형** — Identity and morphology: Man with medium facial morphology, rich neutral brown skin, proportionate square lower jaw, defined chin, broad nose, subtly hooded amber-brown eyes and level full brows. Clean-shaven with a compact mouth and subtle upper lip shape.
- **남성형 · 볼살형** — Identity and morphology: Man with full facial morphology, warm tawny skin and a hint of middle age, ample cheeks with a softened jaw and a strong rounded chin, broader rounded nose, gently downturned brown eyes, flat thick brows and compact lips. A touch of silver at the temples. Clean-shaven.
