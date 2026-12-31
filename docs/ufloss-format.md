# The .ufloss project format

`.ufloss` is the project file of UTAU FLOSS. It is a public format: any program can read it, write it and build on it, with no permission and no credit needed. This page, its translation, the [schema](ufloss.schema.json) and the [example](example.ufloss) are in the public domain under [CC0 1.0](ufloss-LICENSE-CC0.txt). The code of UTAU FLOSS is under the GPL; that does not affect programs that write their own reader from this page.

## In short

- JSON text in UTF-8, in a file with the extension `.ufloss`. The largest file UTAU FLOSS opens is 64 MB.
- What has its default value can be left out, and UTAU FLOSS leaves it out. The tables give each default.
- Units are in the names: `offsetMs`, `depthCents`, `gainDb`. Positions and lengths of notes are in ticks.
- A reader ignores fields it does not know. A program that saves a file it opened should keep them if it can; UTAU FLOSS does not.
- Text fields have one line, except `title` and `subtitle` of the showcase.
- A value out of its limits is brought to the nearest one. A note with an impossible time is left out.

The smallest useful file:

```json
{
  "format": "ufloss",
  "formatVersion": 1,
  "project": {
    "tempos": [{ "tick": 0, "bpm": 120 }],
    "tracks": [{ "notes": [{ "tick": 0, "length": 480, "key": 60, "lyric": "la" }] }]
  }
}
```

## Paths

Audio, pictures and voicebanks are not in the file, only their paths. A path inside the folder of the project is written relative to it, with `/`, so the folder can be moved or sent whole. Other paths are absolute.

**Privacy:** an absolute path can show the name of the user of the computer (`/Users/maria/...`). To avoid it, keep the files in the project's folder.

## Versions

`formatVersion` goes up only when an older reader would read the file wrong. New fields alone do not raise it. A reader should refuse a file with a version above the ones it knows, and say why.

## File

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `format` | text | required | Always `"ufloss"`. |
| `formatVersion` | integer | required | `1`. See [Versions](#versions). |
| `generator` | text | empty | The program that wrote the file, for information only. |
| `project` | object | required | The song. |
| `showcase` | object | empty | The video made from the song. Other programs can ignore it. |

## Project

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `name` | text | `"Untitled"` | Name of the song. |
| `ticksPerBeat` | number | `480` | Ticks in a quarter note, for every `tick` and `length` of the file. |
| `tempos` | list | 120 BPM | Tempo changes: `{ "tick", "bpm" }`. The one at tick 0 is the starting tempo. `bpm` goes up to 1000. |
| `singer` | object | none | [Singer](#singer) of the tracks that do not name one. |
| `flags` | text | empty | Resampler flags for all notes. |
| `phonemizer` | text | empty | Phonemizer file, without extension. Empty: automatic. |
| `pitchMode` | text | `"points"` | Which pitch the notes use: `"points"` (`pitch`) or `"bend"` (`pitchBend`). |
| `activeTrack` | integer | `0` | Track selected in the editor, counted from 0. |
| `tracks` | list | one empty | [Tracks](#track), at most 256. |
| `backings` | list | empty | [Instrumentals](#instrumental), at most 32. |

## Singer

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `name` | text | empty | Name to show when the singer is not found. |
| `path` | path | empty | Folder of the voicebank. |

## Track

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `name` | text | `"Layer N"` | Name of the track. |
| `color` | color | own color | `"#RRGGBB"`, the color of the notes. |
| `singer` | object | the project's | [Singer](#singer) of this track. |
| `flags` | text | empty | Resampler flags for the notes of the track. |
| `phonemizer` | text | the project's | Phonemizer of this track. `"@automatic"`: automatic, even if the project has one. |
| `volume` | number | `1` | Linear gain, 0 to 2. |
| `pan` | number | `0` | -1 (left) to 1 (right). |
| `opacity` | number | `1` | 0.1 to 1, only on screen. |
| `muted` | boolean | `false` | No sound. |
| `solo` | boolean | `false` | Only the tracks in solo play. |
| `visible` | boolean | `true` | Shown in the piano roll. |
| `effects` | list | empty | [Effects](#effect), in the order they are applied. |
| `notes` | list | empty | [Notes](#note), in any order. |

## Effect

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `kind` | text | required | A built-in effect (`"reverb"`, `"delay"`...) or `"vst3:<bundle>#<class id>"`. |
| `name` | text | empty | Name shown. |
| `bypassed` | boolean | `false` | In the list, but not applied. |
| `params` | list | empty | `{ "id", "value" }`, in the units of each effect. |
| `state` | text | empty | State of a VST3 plugin, in base64. |

## Note

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `tick` | number | required | Start, 0 or later. |
| `length` | number | required | Length in ticks, above 0. |
| `key` | integer | `60` | MIDI key, 0 to 127; 60 is C4. |
| `lyric` | text | `"a"` | Syllable or alias to sing. `"+"` and `"-"` hold the note before. |
| `intensity` | integer | `100` | Volume, 0 to 200 %. |
| `modulation` | integer | `0` | How much of the recording's own pitch stays, -200 to 200 %. |
| `velocity` | integer | `100` | Consonant velocity, 0 to 200. Each 100 above halves the consonant. |
| `flags` | text | empty | Resampler flags of this note. |
| `voiceColor` | text | empty | Voice color of the bank. Empty: the default one. |
| `toneKey` | integer | the note's | Key used to choose the sample in the prefix map, 0 to 127. |
| `transitionAlias` | text | automatic | Alias of the transition sung into this note. |
| `phonemizer` | text | the track's | Phonemizer of this note. |
| `consonantPercent` | integer | `100` | Length of the consonant, 25 to 400 % of the recording. |
| `vowelPercent` | integer | `100` | Length of the vowel inside the fixed part, 25 to 400 %. |
| `parts` | list | empty | The same for the other samples of the note: `{ "part", "consonantPercent", "vowelPercent" }`. `part` is below 0 for the ones before the main sample (-1 is the nearest) and above 0 for the ones after. |
| `preutteranceMs` | number | the oto's | Preutterance, in place of the oto.ini's. |
| `overlapMs` | number | the oto's | Overlap, in place of the oto.ini's. |
| `startPointMs` | number | `0` | How much of the start of the sample is skipped (STP). |
| `portamentoMs` | number | `80` | Length of the automatic glide when `pitch` has no points, 0 to 500. |
| `pitch` | object | no points | [Pitch points](#pitch). |
| `pitchBend` | object | empty | [Freehand pitch](#pitchbend). |
| `vibrato` | object | none | [Vibrato](#vibrato). |
| `envelope` | object | defaults | [Volume envelope](#envelope). |
| `curves` | object | empty | [Curves](#curves). |

Notes can overlap. Silence is where there is no note: there are no rest notes, and a note with the lyric `R` is ignored.

### pitch

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `startMs` | number | `-40` | Where the line starts, from the start of the note. Below 0 is before it. |
| `startSemitones` | number | `0` | Height at the start, from the key of the note. |
| `points` | list | empty | `{ "widthMs", "semitones", "shape" }`: time from the point before, height from the key (default 0) and the shape of the line that reaches it. |

`shape` is the way to the point: `"s"` (default, slow at both ends), `"linear"`, `"r"` (fast, then slow) or `"j"` (slow, then fast). After the last point, its height stays until the end of the note, so the last one is normally 0.

### pitchBend

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `startMs` | number | `0` | Time of the first value, from the start of the note. |
| `cents` | list | empty | Numbers, one every 5 ms, joined by straight lines. |

### vibrato

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `lengthPercent` | number | `0` | Part of the note that has vibrato, counted from its end. 0: none. |
| `periodMs` | number | `180` | Time of one wave. |
| `depthCents` | number | `35` | Height of the wave to each side. |
| `fadeInPercent` | number | `20` | Fade in, % of the vibrato. |
| `fadeOutPercent` | number | `20` | Fade out, % of the vibrato. |
| `phasePercent` | number | `0` | Where in the wave it starts, % of one wave. |
| `offsetPercent` | number | `0` | Moves the wave up or down, % of the depth. |
| `volumePercent` | number | `0` | How much the volume follows the wave, -100 to 100. |

### envelope

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `p1Ms`, `v1Percent` | number | `0`, `0` | First point: time from the start of the sample, and volume. |
| `p2Ms`, `v2Percent` | number | `5`, `100` | Second point: time after the first. |
| `p5Ms`, `v5Percent` | number | `0`, `100` | Optional middle point: time after the second. |
| `p3Ms`, `v3Percent` | number | `35`, `100` | Point before the last: time before the last. |
| `p4Ms`, `v4Percent` | number | `0`, `0` | Last point: time before the end. |

### Curves

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `intensity` | curve | empty | 0 to 200 %, in place of `intensity`. |
| `modulation` | curve | empty | 0 to 200 %, in place of `modulation`. |
| `vibratoCents` | curve | empty | Depth of the vibrato, 0 to 100 cents. When present, replaces the length, depth and fades of `vibrato`. |
| `tension` | curve | empty | -100 to 100, the `T` flag of the Tainah resampler. |
| `nasality` | curve | empty | 0 to 100, the `N` flag. |
| `growl` | curve | empty | 0 to 100, the `G` flag. |

A curve is a list of pairs `[milliseconds from the start of the note, value]`, in order of time, joined by straight lines.

## Instrumental

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `path` | path | required | Audio file. |
| `offsetMs` | number | `0` | Above 0, the audio starts after the song; below, before. At most an hour. |
| `gainDb` | number | `0` | -60 to 12. |
| `muted` | boolean | `false` | No sound. |
| `effects` | list | empty | [Effects](#effect), applied to the audio before its volume. |

## Showcase

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `title`, `subtitle` | text | song, singers | When present, even empty, they replace the automatic ones. |
| `aspect` | text | `"vertical"` | `"vertical"` (9:16), `"horizontal"` (16:9) or `"square"`. |
| `resolution` | integer | `1080` | Short side, 360 to 2160 pixels. |
| `framesPerSecond` | integer | `30` | 30 or 60. |
| `rangeStartSeconds`, `rangeEndSeconds` | number | `0`, `0` | Part of the song in the video. An end of 0 is the end of the song. |
| `background` | path | a gradient | Background picture. |
| `backgroundBlur`, `backgroundDim` | integer | `30`, `40` | 0 to 100. |
| `singerPicture` | path | the singer's own | Picture of the singer. |
| `singerSizePercent` | integer | `80` | 20 to 150. |
| `singerSide` | text | `"center"` | `"left"`, `"center"` or `"right"`. |
| `singerReacts` | boolean | `true` | The picture moves when a note starts. |
| `pianoRollSeconds` | number | `6` | Time it shows, 2 to 20. |
| `pianoRollDim` | integer | `45` | Darkness behind it, 0 to 90. |
| `noteRoundness` | integer | `100` | 0 (square) to 100 (round). |
| `lyricTrack` | integer | automatic | Track that gives the lyrics, from 0. Without it, the one with the most notes. |
| `lyricSizePercent` | integer | `100` | 50 to 200. |
| `lyricEffect` | text | `"wipe"` | `"wipe"`, `"fade"` or `"bounce"`. |
| `lyricEdits` | list | empty | Lyrics changed only in the video: `{ "track", "tick", "key", "text", "line" }`. The first three find the note. An empty `text` joins the note to the syllable before. `line` is `"new"` (starts a line), `"same"` (stays on it) or absent. |
| `visualizer` | text | `"bars"` | `"bars"`, `"wave"` or `"ring"`. Shown or hidden in [layers](#layers). |
| `visualizerBars` | integer | `48` | 8 to 128. |
| `glow` | boolean | `true` | Glow that pulses with the music. |
| `particleShape` | text | `"lights"` | `"lights"`, `"stars"`, `"hearts"`, `"snow"` or `"petals"`. |
| `particleAmountPercent` | integer | `100` | 0 to 300. |
| `vignette` | integer | `0` | Dark corners, 0 to 100. |
| `theme` | text | `"default"` | Theme chosen in the window, only as a label: the look is in the other fields. |
| `customColors` | boolean | `false` | Uses the colors below. Off, they come from the track. |
| `accentColor`, `backgroundColor`, `textColor` | color | `#00a5e1`, `#003045`, `#ffffff` | Accent, top of the background gradient, and text. |
| `font` | text | the system's | Font family. |
| `titleSizePercent` | integer | `100` | 50 to 200. |
| `textOutline` | boolean | `false` | Outline around the text instead of a shadow. |
| `layers` | list | the default stack | [Layers](#layers), from the back to the front. |

### Layers

The picture of the video is a stack of layers, as in a video editor. The first one is at the back. Each item:

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `kind` | text | required | `"background"`, `"particles"`, `"vignette"`, `"visualizer"`, `"singer"`, `"pianoRoll"`, `"lyrics"`, `"title"`, `"progress"`, `"image"` or `"text"`. Each of the first nine is in the list once. |
| `name` | text | the kind's | Name shown in the window. |
| `visible` | boolean | `true` | Shown in the video. |
| `locked` | boolean | `false` | Not moved, trimmed or removed in the window. |
| `opacityPercent` | integer | `100` | 0 to 100. |
| `startSeconds` | number | `0` | Second of the song when it starts. |
| `endSeconds` | number | `0` | Second when it ends. 0: until the end of the video. |
| `offsetXPercent`, `offsetYPercent` | number | `0` | Moves it, in % of the frame, from -100 to 100. Only for the layers with a place of their own: singer, visualizer, piano roll, lyrics, title, picture and text. |
| `scalePercent` | integer | `100` | 20 to 300, around its center. |
| `path` | path | required for `image` | The picture. |
| `text` | text | empty | What a `text` layer says. |
| `color` | color | `textColor` | Color of a `text` layer. |

- The order of the list is the order of the stack. A built-in kind that the list does not name is hidden.
- The colors, sizes and lyrics of each kind are the fields above, not in the layer.
- A kind this reader does not know is left out. At most 64 layers, 55 of them pictures and texts.
- Files without `layers` have the default stack, and the switches of the older versions are read: `singer`, `pianoRoll`, `lyrics`, `particles` and `progressBar` (booleans) and `visualizer: "off"`. UTAU FLOSS does not write them.
- The default stack, from the back: background, particles, vignette, singer, visualizer, piano roll, lyrics, title, progress. With the `"ring"` visualizer, the visualizer is behind the singer. `layers` is left out when it is the default stack.

## Complete example

```json
{
  "format": "ufloss",
  "formatVersion": 1,
  "generator": "UTAU FLOSS",
  "project": {
    "name": "Example",
    "ticksPerBeat": 480,
    "tempos": [
      { "tick": 0, "bpm": 120 },
      { "tick": 1920, "bpm": 126.5 }
    ],
    "singer": { "name": "Example Singer", "path": "voice/Example Singer" },
    "flags": "g-3",
    "tracks": [
      {
        "name": "Lead",
        "color": "#00A5E1",
        "notes": [
          { "tick": 0, "length": 480, "key": 60, "lyric": "ka" },
          { "tick": 480, "length": 480, "key": 62, "lyric": "ze", "velocity": 120, "pitch": { "startMs": -60, "points": [{ "widthMs": 90, "shape": "j" }] } },
          { "tick": 960, "length": 960, "key": 64, "lyric": "no", "vibrato": { "lengthPercent": 60, "depthCents": 25 }, "envelope": { "p3Ms": 80, "v3Percent": 90 }, "curves": { "tension": [[0, 0], [500, 30]] } }
        ]
      },
      {
        "name": "Harmony",
        "color": "#E05A9F",
        "volume": 0.6,
        "pan": -0.3,
        "effects": [
          { "kind": "reverb", "name": "Reverb", "params": [{ "id": "mix", "value": 20 }] }
        ],
        "notes": [
          { "tick": 960, "length": 960, "key": 67, "lyric": "no", "voiceColor": "Soft" }
        ]
      }
    ],
    "backings": [
      { "path": "audio/instrumental.wav", "offsetMs": 250, "gainDb": -3 }
    ]
  },
  "showcase": {
    "title": "Example",
    "subtitle": "Example Singer",
    "aspect": "horizontal",
    "background": "pictures/sky.jpg",
    "lyricEdits": [
      { "track": 0, "tick": 480, "key": 62, "text": "zé", "line": "same" }
    ]
  }
}
```
