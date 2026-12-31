# How to make a phonemizer

**English** | [Português (Brasil)](phonemizers.pt-BR.md)

A phonemizer decides which samples of the voicebank sing each note. You write `ka` in the note and it picks `- ka`, `a ka`, `a k` + `ka`...

In UTAU FLOSS it is a text file. There is nothing to program or compile: edit it in Notepad, TextEdit or any text editor, save, and the program sings with the changes.

## Start in 1 minute

1. Load your voicebank.
2. Open `Voice → Phonemizer → New Phonemizer...`. The **Phonemizer Builder** opens, with the sounds of your voicebank already filled in.
3. Give it a name, check the vowels and consonants (`2. Sounds`), and pick how the voicebank was recorded (`3. Method`).
4. Try some lyrics in `5. Test` and press `OK`. The chosen aliases appear under each note in the piano roll.

The builder writes the same text file this guide explains: the `Text` tab shows it, and `4. Rules` shows each formula with what it does in words. To edit the file in your own text editor instead, use `Edit This Phonemizer as Text`.

If the song is playing, it goes on from the same point with the new version. If there is a mistake, the bar at the bottom shows the line number, and the last version that worked keeps singing. Rest the mouse on the warning to see every mistake.

To start from one that already works, choose it in the menu and click `Edit This Phonemizer` (or `... as Text`). You edit a copy; delete the copy from the folder and the original comes back.

The menu groups the phonemizers by language. Those that come with the program:

| Language | Phonemizer | For |
|---|---|---|
| Portuguese (Brazil) | `PT-BR VCCV` | BRAPA VCCV voicebanks, with CVVC joins |
| | `PT-BR CVC` | BRAPA CVC voicebanks |
| | `PRIZMA PT-BR` | CVVC voicebanks of the PRIZMA method, such as EDDIE V3. You write `An`, `e'`, `o'` or `ã`, `é`, `ó`. Clusters become CV + CV: `tra` is `t a` + `r a` |
| Japanese | `JA VCV + CVVC` | Japanese VCV, CVVC and CV voicebanks, in kana or romaji |
| English | `EN Arpasing` | English Arpasing voicebanks, with a dictionary of 134,000 words |
| French | `FR VCCV` | French VCCV voicebanks (m2RUg), with a dictionary |
| | `FR CVVC` | French CVVC voicebanks, with a dictionary |
| Russian | `RU VCCV` | Russian VCCV voicebanks, lyrics in Cyrillic |
| | `RU CVC` | Russian CVC voicebanks, lyrics in Cyrillic |
| Polish | `PL VCCV` | Polish VCCV voicebanks, lyrics in Polish spelling |
| Chinese | `ZH CVVC + VCV` | Chinese CVVC and VCV voicebanks, in pinyin or characters |
| Arabic | `AR CVC + VCCV` | Arabic CVC+, VCCV and C+V voicebanks, in Arabizi or vowelled script |

To put yours under a language, write it at the top of the file: `language = pt-BR` (a language code such as `en`, `ja`, `es`). Without it, the name decides: one starting with `PT-BR`, `JA`, `EN`... goes under that language, and the others under Other languages.

## The smallest phonemizer

```
name = Simple CV

[vowels]
a e i o u

[consonants]
b d f g k l m n p r s t

[note]
{c}{v}
{v}
```

- `[vowels]` and `[consonants]` say which sounds exist.
- `[note]` holds the formulas. In `ka`, `{c}` is `k`, `{v}` is `a`, and `{c}{v}` becomes the alias `ka`.
- The note `a` has no consonant, so the first formula does not fit and the second is used.

## The golden rule

> Formulas are tried from top to bottom. The first one whose aliases all exist in the voicebank is used.

This is what lets you mix methods: put your favourite on top and the alternatives below. If a piece of the formula is empty (such as `{pv}` at the start of the song, where there is no previous vowel), that formula is skipped.

## The three marks

| Mark | Meaning | Example |
|---|---|---|
| `>` | then (one sample, then the other) | `{pv} {c} > {c}{v}` sings `a k` and then `ka` |
| <code>&#124;</code> | or (the first that exists) | <code>- {c}{v} &#124; {c}{v}</code> |
| `( )` | only if it exists; skipped otherwise | `({pv} {c}) > {c}{v}` |

Spaces count: `{c}{v}` is `ka`, `{c} {v}` is `k a`. Copy the way your voicebank's `oto.ini` does it. Any other text goes into the alias as it is: `- {v}`, `_{c}{v}`, `{v} R`.

In `[note]`, the last sample is the one that holds the vowel, and it lands on the beat. The ones before it are fitted into the end of the previous note. That is why the last one cannot be in `( )`.

## The pieces

Example: the current note is `tras` (`t r a s`), the previous one is `pa` and the next one is `mi`.

| Piece | What it is | In the example |
|---|---|---|
| `{c}` | all consonants before the vowel, together | `tr` |
| `{c1}` `{c2}` ... `{c9}` | the 1st, 2nd... consonant | `t`, `r`, empty |
| `{cl}` | the last consonant before the vowel | `r` |
| `{ci}` `{ci1}` `{ci2}`... | the ones before the last, together and one by one | `t`, `t`, empty |
| `{v}` | the vowel | `a` |
| `{cv}` | consonants and vowel; also fits a note with only a vowel | `tra` |
| `{f}` | everything after the vowel, together | `s` |
| `{f1}` `{f2}` ... `{fl}` | the 1st, 2nd... and last sound after the vowel | `s`, empty, `s` |
| `{pv}` | vowel of the previous note, if it ends in a vowel | `a` |
| `{pc}` | final consonant of the previous note, if it ends in a consonant | empty |
| `{p}` | last sound of the previous note, whatever it is | `a` |
| `{nc}` | first consonant of the next note | `m` |
| `{nv}` | vowel of the next note, if it starts with a vowel | empty |
| `{n}` | first sound of the next note, whatever it is | `m` |
| `{lyric}` | the text of the note as written | `tras` |
| `{hira}` | the syllable in hiragana (`ka` becomes `か`) | - |

The pieces of the previous and next notes are empty when there is a rest in between.

## Sounds after the vowel: `[end]`

The formulas in `[end]` work the same way but play after the held vowel. They are for final consonants, diphthongs and breaths:

```
[end]
{v} {f1}
last => {v} -
```

`mar` becomes `ma` and then `a r`. A note without a final consonant, before a rest, ends with `a -`. This section is optional.

## Conditions

Write the condition before `=>`. With commas, all of them must hold.

| Condition | Holds when |
|---|---|
| `first` | the note comes after a rest (or is the first one) |
| `last` | the note comes before a rest (or is the last one) |
| `f1` | there is something in `{f1}`; works with any piece |
| `c1 = s z` | the first consonant is `s` or `z` |
| `pv != i u` | the previous vowel is neither `i` nor `u` |
| `v = {pv}` | two pieces are the same: the vowel is the previous one again |
| `!first`, `!f1` | the opposite |

```
[note]
first, c = k t p => - {c}{v}
```

## Repeating: `( )*`

Clusters have any number of consonants. With a `*` after the brackets, the item is sung again for the next consonant, and the next, until they are over:

```
[note]
({c1} {c2})* > {cl} {v}
```

`s t r a` becomes `s t`, `t r`, `r a`. Each time, `{c1}` `{c2}` move one consonant forward. Pairs missing from the voicebank are skipped. It works with `{f1}` and `{ci1}` too.

## Holding: `+`

A formula that is only `+` sings no new sample: the previous note goes on, as if this one were a `+`.

```
[note]
!c, v = {pv} => +
```

## Writing lyrics the normal way

Sounds separated by spaces are read as they are: `ch a` is the sound `ch` and the sound `a`. Letters written together are spelling, and go through `[letters]`:

```
[letters]
c q = k
ph = f
ee = i
```

So `phee` becomes `f i`. Longer groups of letters come first. Without `[letters]`, joined text is split by the names of the sounds.

The same letters can sound different depending on what is around them. `_` is the edge of the word and `~` is a vowel:

```
[letters]
_kn = n
e_ = i
~s~ = z
am~ = a m
```

`_kn` only at the start of the word, `e_` only at the end, `~s~` only between vowels, `am~` only before a vowel. The spelling that asks for more wins. To use one of these two characters as a letter, write `\` before it.

Capital letters can be sounds of their own: with `E = eh`, `bE` is `b eh` and `be` is still `b e`. A capital that is not in the list is read as the small letter.

For words that break the rules use `[words]`, which applies to the whole text of the note:

```
[words]
one = w a n
```

### Whole words

A word with several syllables is spread over the `+` notes after it, one each. `chocolate`, `+`, `+`, `+` sings `cho`, `co`, `la`, `te`. If there are not enough `+`, the syllables left over share the last note; if there are too many, the last syllable is held. `+~` always holds.

A new syllable starts at each vowel of `[vowels]`, with all the consonants before it.

### Exact sounds

- Starting with `?`, the note uses exactly that alias and skips the formulas: `?a ka`.
- Sounds in `[ ]` after the word are used instead of reading it: `read[r iy d]`.
- With the line `spaces = alias` at the top of the file, any lyric with a space is already an alias. It suits Japanese songs written as `a ka`.

### Dictionary

For languages whose spelling does not follow rules, put a list of words in a file inside the `dictionaries` folder, next to your phonemizers, and write its name (without `.txt`) at the top of the phonemizer:

```
dictionary = my words
```

The file has one word per line, with sounds that are in your lists:

```
hello = hh ah l ow
world = w er l d
```

Files in the CMUdict layout (`HELLO  HH AH0 L OW1`) also work. Words that are not there go through `[letters]`. A voicebank that comes with a `phonemizer.txt` can have the dictionary next to it.

### Any consonant

A `*` in `[consonants]` accepts any other sound separated by spaces as a consonant, for voicebanks with extra ones.

## Groups and maps

A group names several sounds, to use in conditions:

```
[groups]
stops = p t k b d g

[note]
c1 = stops => - {c}{v}
```

A map changes the name of a sound only inside the alias. Use it when the voicebank writes the same sound in two ways. Here `{pv.short}` becomes `a` when the previous vowel is `an`, and stays the same for the others:

```
[map short]
an = a
en = e

[note]
({pv.short} {c}) > {c}{v}
```

## Length

The timing of each sample comes from the `oto.ini` (preutterance and overlap). To set a length yourself, write `@` after the alias:

- `({pv} {c}) @90 > {c}{v}`: the transition lasts 90 ms.
- `{v} {f1} @30%`: takes 30% of the note.

When a note is too short, all its transitions shrink in the same proportion.

## Methods ready to copy

### VCV

```
name = VCV

[vowels]
a e i o u
[consonants]
b d f g k l m n p r s t

[note]
first => - {cv}
{pv} {cv}
{cv}

[end]
last => {v} -
```

`ka za` → `- ka`, `a za`, `a -`

### CVVC

```
name = CVVC

[vowels]
a e i o u
[consonants]
b d f g k l m n p r s t

[note]
first => (- {c}) > {cv}
({pv} {c}) > {cv}

[end]
{v} {f1}
last => {v} -
```

`ka za` → `ka`, `a z` + `za`, `a -`

### CVC

```
name = CVC

[vowels]
a e i o u
[consonants]
b d f g k l m n p r s t

[note]
first => - {cv} | {cv}
{cv}

[end]
{v}{f1} > ({f1} {f2})
{v} {f1} > ({f1} {f2})
```

`kat` → `ka` + `at`

### VCCV (consonant clusters)

```
name = VCCV

[vowels]
a e i o u
[consonants]
b d f g k l m n p r s t

[note]
({p} {c1}) > ({c1} {c2}) > _{c2}{v} | {c2}{v}
({p} {c1}) > {c1}{v}
first => - {v}
{p} {v}
{v}

[end]
{v} {f1} > ({f1} {f2})
last => {v} -
```

`a tra` → `- a`, `a t` + `t r` + `_ra`, `a -`

### VCV + CVVC mixed

```
name = VCV + CVVC

[vowels]
a e i o u
[consonants]
b d f g k l m n p r s t

[note]
first => - {cv}
{pv} {cv}
({pv} {c}) > {cv}

[end]
{v} {f1}
last => {v} -
```

If the voicebank has `a ka`, it sings VCV. If not, it uses `a k` + `ka`. If `a k` is missing too, it sings just `ka`.

## Where the files are

- Yours: `Voice → Phonemizer → Open Phonemizers Folder`. To share one, send the `.txt`; to install someone else's, put the file in that folder.
- The voicebank's: if you make voicebanks, put a `phonemizer.txt` in its main folder. It appears in the menu as `From the voicebank`.

The choice is saved in the project, by file name only. The file itself does not go along. With `Automatic`, everything works as it always did.

## File details

- `#` at the start of a line or after a space begins a comment.
- To use `# > | ( ) { } = , @` inside an alias, put `\` before it: `{v} \#`.
- Section names can be in English or Portuguese: `[vowels]`/`[vogais]`, `[consonants]`/`[consoantes]`, `[letters]`/`[letras]`, `[words]`/`[palavras]`, `[groups]`/`[grupos]`, `[map x]`/`[troca x]`, `[note]`/`[nota]`, `[end]`/`[fim]`.
- The folder only lists the `.txt` files directly in it; `dictionaries` is for dictionaries.
- A sound can be in both lists, like the Japanese `n`: before a vowel it is a consonant, otherwise a vowel.
- Save as plain text in UTF-8. In TextEdit on the Mac: `Format → Make Plain Text`.
- Prefixes and suffixes from `prefix.map` are added by themselves; leave them out of the formulas.

## It did not work?

| Problem | What to check |
|---|---|
| `no alias` appears under the note | Does the alias exist in the `oto.ini` with the same spaces? Is a sound missing from the lists? |
| The transition is missing | It is in `( )` and the voicebank does not have it, or there is a rest between the notes |
| The wrong formula is used | Another line above also fits. Change the order or add a condition |
| Nothing changes on save | Is the open file the one in the phonemizers folder? Is it checked in the menu? |
