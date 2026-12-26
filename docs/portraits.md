# Pictures by voice color

UTAU FLOSS can change the singer's icon and the standing picture behind the notes with the voice color, or
the prefix and suffix, of the note being played or selected. The settings live in `portraits.yaml` at the
root of the voicebank. OpenUtau and classic UTAU ignore the file.

## In the program

1. Load the voicebank.
2. Open **View > Singer Portrait > Pictures by Voice Color...** (or "Save and set pictures..." in the voice
   color map).
3. Under **Default**, choose the icon and standing picture used when no rule applies.
4. Use **One rule per color** and choose each one's pictures.
5. Save. Pictures from outside the voicebank are copied into its `portraits` folder.

The same menu chooses the transition (fade, slide, zoom, curtain or none) or turns the changes off.

## The file

```yaml
version: 1
transparent_background: true   # cuts the flat background of pictures without transparency (BMP)
default:
  icon: EDDIE V3.bmp
  portrait: retrato.bmp
rules:                          # the first that matches wins
  - name: VML
    colors: [VML]
    icon: EDDIE V3 VML.bmp
    portrait: retrato2.bmp
  - name: English
    suffixes: [_EN]
    portrait: retrato3.bmp
```

- `colors`: voice color names (those of `character.yaml`).
- `prefixes` and `suffixes`: of the alias the note sings. The pitch prefix or suffix of `prefix.map` is
  disregarded.
- A rule with colors and suffixes needs both. A rule with no condition matches nothing.
- Paths are relative to the voicebank folder.
- A PNG with transparency looks better than a BMP.
