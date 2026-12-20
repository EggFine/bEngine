# 《海风来信》资源清单

[剧本](Assets/Tide.vn) 为本示例创作。[配乐](Assets/tide.wav) 使用合成琴音与海浪底噪，[车站提示音](Assets/bell.wav) 使用双音钟声，均为本示例原创合成。没有录制人声。

[Tide.ttf](Assets/Tide.ttf) 是 Noto Sans SC 的静态子集，由 [Font.py](Font.py) 生成，包含常用简体字、剧本文字与界面文字。[字体许可](Assets/Noto-OFL.txt) 随程序分发。

四张 PNG 均使用内置 imagegen 工具生成。下列内容为生成和编辑时使用的完整提示词。

## [日落背景](Assets/coast.png)

```text
Use case: illustration-story. Asset type: full-bleed background plate for an original 16:9 visual novel called Letters on the Tide. A breathtaking hand-painted anime film still, wide landscape 16:9. Eye-level on an empty, nostalgic coastal railway platform beside an intensely luminous turquoise ocean at late summer golden hour, moments before sunset. Beyond a simple low sea-green iron railing, the sparkling sun path on rippling water and a peach sun left of center, layered hazy island headlands, a tiny distant white lighthouse, three swallows, high towering ivory and pink cumulus clouds in a saturated ocean-blue sky. The roof of an old wooden open-sided station shelter frames the upper right corner, a train track and platform edge recede into the distance on the right, sunlit foliage and white seaside flowers at the far left. Steep warm slanting sunlight from camera left, long soft shadows across the paving. Fine clean ink under rich gouache painting, wonderful atmospheric depth, nostalgic, peaceful, cinematic warm yellows and luminous aquas, little wind glints. Horizon just above center. Allow room at 65 percent from the left for a foreground character sprite to be superimposed later. Absolutely no people, no characters, no silhouettes, no text, no letters or symbols, no UI, no logos, no watermark, no borders. Output wide panoramic landscape composition.
```

## [许夏立绘](Assets/xia.png)

```text
Use case: illustration-story. Asset type: one transparent PNG visual novel character sprite, portrait composition. Original beautiful hand-drawn anime illustration of a 24-year-old East Asian woman railway town postal worker, kind warm expression, a hint of wistfulness, looking directly at the viewer with expressive teal eyes, three-quarter body gently turned toward image left. Dark midnight teal collarbone-length bob, windswept strands flowing to image right, small coral-red ribbon barrette on her left, rich golden sunlight rim along the left contour of her hair. Her loose light cream short-sleeved vintage blouse has elegant folds, a deep marine teal high-waisted skirt, little coral silk neck scarf with ends fluttering to the right. Brown leather crossbody satchel strap. She cradles ONE ivory paper envelope sealed with a tiny red wax heart against her chest in both hands, realistic delicate fingers. From the top of her head to upper thighs only. Full head and hair and both elbows comfortably inside frame. Large face, exquisitely fine dark ink lines, clean cel shading with subtle painterly secondary shadows, golden hour light from image left, coastal summer romantic Japanese animation feature film art quality, believable anatomy, sophisticated color. Only the woman and her letter, truly transparent alpha background, no white outline, no borders, no scenery or floating effects, no ground, no text, no watermark.
```

## [入夜背景](Assets/dusk.png)

以 coast.png 为编辑底图。

```text
Use case: lighting-weather. This is the exact background of a visual novel. Create its later dusk variant. Preserve the exact 16:9 landscape camera framing, geometry, position and scale of every element of this painting. Change only the time of day to gorgeous deep indigo blue hour, half an hour after sunset, with a thin line of pink and purple on the horizon. No sun visible anymore. New crescent moon and a few first, subtle stars. Tiny warm lights are on in some of the remote houses and a lantern glows under the canopy at camera right. Beautiful subtle reflections in the ocean, warm golden light on the platform contrasted with the velvety blue-violet sky. Same empty platform, no people, no new infrastructure, no text or graphics or border.
```

## [许夏微笑立绘](Assets/smile.png)

以 xia.png 为编辑底图。

```text
Use case: precise-object-edit. Transparent PNG visual novel character sprite expression variant. Change only her expression to an endearing bright, relieved smile with both eyes gently closed in smiling arcs, slight rosy blush, slightly open smiling mouth. Keep the same hand-painted cel animation style and exact lighting, face shape, hair, eyes position, anatomy, pose, hands, clothing, the letter, scarf, wind, framing, size and placement, margins and camera angle identical. Preserve actual alpha transparency. No glow or backdrop. Portrait format like input. No text.
```
