# O formato de projeto .ufloss

`.ufloss` é o arquivo de projeto do UTAU FLOSS. É um formato público: qualquer programa pode ler, gravar e partir dele, sem pedir permissão nem dar crédito. Esta página, a tradução dela, o [schema](ufloss.schema.json) e o [exemplo](example.ufloss) estão em domínio público, sob a [CC0 1.0](ufloss-LICENSE-CC0.txt). O código do UTAU FLOSS está sob a GPL; isso não afeta programas que escrevam o próprio leitor a partir desta página.

## Em resumo

- Texto JSON em UTF-8, num arquivo com a extensão `.ufloss`. O maior arquivo que o UTAU FLOSS abre tem 64 MB.
- O que está no valor padrão pode ficar de fora, e o UTAU FLOSS deixa de fora. As tabelas dão cada padrão.
- A unidade está no nome: `offsetMs`, `depthCents`, `gainDb`. Posição e duração das notas são em ticks.
- Um leitor ignora os campos que não conhece. Um programa que salva um arquivo que abriu deve mantê-los, se puder; o UTAU FLOSS não mantém.
- Os campos de texto têm uma linha, fora `title` e `subtitle` do Showcase.
- Um valor fora do limite é trazido para o mais próximo. Uma nota com tempo impossível fica de fora.

O menor arquivo útil:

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

## Caminhos

Áudios, imagens e voicebanks não vão no arquivo, só os caminhos. Um caminho dentro da pasta do projeto é gravado relativo a ela, com `/`, e assim a pasta pode ser movida ou enviada inteira. Os outros são absolutos.

**Privacidade:** um caminho absoluto pode mostrar o nome do usuário do computador (`/Users/maria/...`). Para evitar, deixe os arquivos na pasta do projeto.

## Versões

`formatVersion` só sobe quando um leitor antigo leria o arquivo errado. Campos novos, sozinhos, não mudam a versão. Um leitor deve recusar um arquivo de versão maior que as que conhece e dizer o motivo.

## Arquivo

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `format` | texto | obrigatório | Sempre `"ufloss"`. |
| `formatVersion` | inteiro | obrigatório | `1`. Veja [Versões](#versões). |
| `generator` | texto | vazio | O programa que gravou o arquivo, só para informação. |
| `project` | objeto | obrigatório | A música. |
| `showcase` | objeto | vazio | O vídeo feito com a música. Outros programas podem ignorar. |

## Projeto

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `name` | texto | `"Untitled"` | Nome da música. |
| `ticksPerBeat` | número | `480` | Ticks numa semínima, para todo `tick` e `length` do arquivo. |
| `tempos` | lista | 120 BPM | Mudanças de tempo: `{ "tick", "bpm" }`. A do tick 0 é o tempo inicial. `bpm` vai até 1000. |
| `singer` | objeto | nenhum | [Cantor](#cantor) das trilhas que não indicam um. |
| `flags` | texto | vazio | Flags do resampler para todas as notas. |
| `phonemizer` | texto | vazio | Arquivo do fonemizador, sem extensão. Vazio: automático. |
| `pitchMode` | texto | `"points"` | Qual pitch as notas usam: `"points"` (`pitch`) ou `"bend"` (`pitchBend`). |
| `activeTrack` | inteiro | `0` | Trilha selecionada no editor, contada a partir de 0. |
| `tracks` | lista | uma vazia | [Trilhas](#trilha), no máximo 256. |
| `backings` | lista | vazio | [Instrumentais](#instrumental), no máximo 32. |

## Cantor

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `name` | texto | vazio | Nome a mostrar quando o cantor não é encontrado. |
| `path` | caminho | vazio | Pasta do voicebank. |

## Trilha

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `name` | texto | `"Layer N"` | Nome da trilha. |
| `color` | cor | uma própria | `"#RRGGBB"`, a cor das notas. |
| `singer` | objeto | o do projeto | [Cantor](#cantor) desta trilha. |
| `flags` | texto | vazio | Flags do resampler para as notas da trilha. |
| `phonemizer` | texto | o do projeto | Fonemizador desta trilha. `"@automatic"`: automático, mesmo que o projeto tenha um. |
| `volume` | número | `1` | Ganho linear, de 0 a 2. |
| `pan` | número | `0` | De -1 (esquerda) a 1 (direita). |
| `opacity` | número | `1` | De 0.1 a 1, só na tela. |
| `muted` | booleano | `false` | Sem som. |
| `solo` | booleano | `false` | Só as trilhas em solo tocam. |
| `visible` | booleano | `true` | Aparece no piano roll. |
| `effects` | lista | vazio | [Efeitos](#efeito), na ordem em que são aplicados. |
| `notes` | lista | vazio | [Notas](#nota), em qualquer ordem. |

## Efeito

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `kind` | texto | obrigatório | Um efeito interno (`"reverb"`, `"delay"`...) ou `"vst3:<pacote>#<id da classe>"`. |
| `name` | texto | vazio | Nome mostrado. |
| `bypassed` | booleano | `false` | Na lista, mas não aplicado. |
| `params` | lista | vazio | `{ "id", "value" }`, nas unidades de cada efeito. |
| `state` | texto | vazio | Estado de um plugin VST3, em base64. |

## Nota

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `tick` | número | obrigatório | Início, 0 ou mais. |
| `length` | número | obrigatório | Duração em ticks, acima de 0. |
| `key` | inteiro | `60` | Tecla MIDI, de 0 a 127; 60 é C4. |
| `lyric` | texto | `"a"` | Sílaba ou alias a cantar. `"+"` e `"-"` prolongam a nota anterior. |
| `intensity` | inteiro | `100` | Volume, de 0 a 200 %. |
| `modulation` | inteiro | `0` | Quanto fica do pitch da própria gravação, de -200 a 200 %. |
| `velocity` | inteiro | `100` | Velocidade da consoante, de 0 a 200. Cada 100 a mais reduz a consoante à metade. |
| `flags` | texto | vazio | Flags do resampler desta nota. |
| `voiceColor` | texto | vazio | Cor de voz do banco. Vazio: a padrão. |
| `toneKey` | inteiro | a da nota | Tecla usada para escolher a amostra no prefix map, de 0 a 127. |
| `transitionAlias` | texto | automático | Alias da transição cantada antes desta nota. |
| `phonemizer` | texto | o da trilha | Fonemizador desta nota. |
| `consonantPercent` | inteiro | `100` | Duração da consoante, de 25 a 400 % da gravação. |
| `vowelPercent` | inteiro | `100` | Duração da vogal dentro da parte fixa, de 25 a 400 %. |
| `parts` | lista | vazio | O mesmo para as outras amostras da nota: `{ "part", "consonantPercent", "vowelPercent" }`. `part` é menor que 0 nas que vêm antes da amostra principal (-1 é a mais próxima) e maior que 0 nas que vêm depois. |
| `preutteranceMs` | número | o do oto.ini | Preutterance, no lugar da do oto.ini. |
| `overlapMs` | número | o do oto.ini | Overlap, no lugar do do oto.ini. |
| `startPointMs` | número | `0` | Quanto do começo da amostra é pulado (STP). |
| `portamentoMs` | número | `80` | Duração do deslize automático quando `pitch` não tem pontos, de 0 a 500. |
| `pitch` | objeto | sem pontos | [Pontos de pitch](#pitch). |
| `pitchBend` | objeto | vazio | [Pitch à mão livre](#pitchbend). |
| `vibrato` | objeto | nenhum | [Vibrato](#vibrato). |
| `envelope` | objeto | os padrões abaixo | [Envelope de volume](#envelope). |
| `curves` | objeto | vazio | [Curvas](#curvas). |

As notas podem se sobrepor. Silêncio é onde não há nota: não existem notas de pausa, e uma nota com a letra `R` é ignorada.

### pitch

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `startMs` | número | `-40` | Onde a linha começa, a partir do início da nota. Menor que 0 é antes dela. |
| `startSemitones` | número | `0` | Altura no começo, a partir da tecla da nota. |
| `points` | lista | vazio | `{ "widthMs", "semitones", "shape" }`: tempo desde o ponto anterior, altura a partir da tecla (padrão 0) e a forma da linha que chega nele. |

`shape` é o caminho até o ponto: `"s"` (padrão, lento nas duas pontas), `"linear"`, `"r"` (rápido, depois lento) ou `"j"` (lento, depois rápido). Depois do último ponto, a altura dele fica até o fim da nota, por isso o último normalmente é 0.

### pitchBend

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `startMs` | número | `0` | Tempo do primeiro valor, a partir do início da nota. |
| `cents` | lista | vazio | Números, um a cada 5 ms, ligados por retas. |

### vibrato

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `lengthPercent` | número | `0` | Parte da nota que tem vibrato, contada do fim. 0: nenhuma. |
| `periodMs` | número | `180` | Tempo de uma onda. |
| `depthCents` | número | `35` | Altura da onda para cada lado. |
| `fadeInPercent` | número | `20` | Entrada gradual, % do vibrato. |
| `fadeOutPercent` | número | `20` | Saída gradual, % do vibrato. |
| `phasePercent` | número | `0` | Em que ponto da onda começa, % de uma onda. |
| `offsetPercent` | número | `0` | Move a onda para cima ou para baixo, % da profundidade. |
| `volumePercent` | número | `0` | Quanto o volume acompanha a onda, de -100 a 100. |

### envelope

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `p1Ms`, `v1Percent` | número | `0`, `0` | Primeiro ponto: tempo desde o começo da amostra, e volume. |
| `p2Ms`, `v2Percent` | número | `5`, `100` | Segundo ponto: tempo depois do primeiro. |
| `p5Ms`, `v5Percent` | número | `0`, `100` | Ponto do meio, opcional: tempo depois do segundo. |
| `p3Ms`, `v3Percent` | número | `35`, `100` | Penúltimo ponto: tempo antes do último. |
| `p4Ms`, `v4Percent` | número | `0`, `0` | Último ponto: tempo antes do fim. |

### Curvas

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `intensity` | curva | vazio | De 0 a 200 %, no lugar de `intensity`. |
| `modulation` | curva | vazio | De 0 a 200 %, no lugar de `modulation`. |
| `vibratoCents` | curva | vazio | Profundidade do vibrato, de 0 a 100 cents. Quando existe, substitui duração, profundidade e fades de `vibrato`. |
| `tension` | curva | vazio | De -100 a 100, a flag `T` do resampler Tainah. |
| `nasality` | curva | vazio | De 0 a 100, a flag `N`. |
| `growl` | curva | vazio | De 0 a 100, a flag `G`. |

Uma curva é uma lista de pares `[milissegundos desde o início da nota, valor]`, em ordem de tempo, ligados por retas.

## Instrumental

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `path` | caminho | obrigatório | Arquivo de áudio. |
| `offsetMs` | número | `0` | Acima de 0, o áudio começa depois da música; abaixo, antes. No máximo uma hora. |
| `gainDb` | número | `0` | De -60 a 12. |
| `muted` | booleano | `false` | Sem som. |
| `effects` | lista | vazio | [Efeitos](#efeito), aplicados ao áudio antes do volume. |

## Showcase

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `title`, `subtitle` | texto | música, cantores | Quando existem, mesmo vazios, substituem os automáticos. |
| `aspect` | texto | `"vertical"` | `"vertical"` (9:16), `"horizontal"` (16:9) ou `"square"`. |
| `resolution` | inteiro | `1080` | Lado menor, de 360 a 2160 pixels. |
| `framesPerSecond` | inteiro | `30` | 30 ou 60. |
| `rangeStartSeconds`, `rangeEndSeconds` | número | `0`, `0` | Trecho da música no vídeo. Fim 0 é o fim da música. |
| `background` | caminho | um degradê | Imagem de fundo. |
| `backgroundBlur`, `backgroundDim` | inteiro | `30`, `40` | De 0 a 100. |
| `singerPicture` | caminho | a do cantor | Imagem do cantor. |
| `singerSizePercent` | inteiro | `80` | De 20 a 150. |
| `singerSide` | texto | `"center"` | `"left"`, `"center"` ou `"right"`. |
| `singerReacts` | booleano | `true` | A imagem se move quando uma nota começa. |
| `pianoRollSeconds` | número | `6` | Tempo que ele mostra, de 2 a 20. |
| `pianoRollDim` | inteiro | `45` | Escurecimento atrás dele, de 0 a 90. |
| `noteRoundness` | inteiro | `100` | De 0 (quadradas) a 100 (redondas). |
| `lyricTrack` | inteiro | automático | Trilha que dá a letra, a partir de 0. Sem ele, a que tem mais notas. |
| `lyricSizePercent` | inteiro | `100` | De 50 a 200. |
| `lyricEffect` | texto | `"wipe"` | `"wipe"`, `"fade"` ou `"bounce"`. |
| `lyricEdits` | lista | vazio | Letra mudada só no vídeo: `{ "track", "tick", "key", "text", "line" }`. Os três primeiros acham a nota. `text` vazio junta a nota à sílaba anterior. `line` é `"new"` (começa uma linha), `"same"` (continua nela) ou ausente. |
| `visualizer` | texto | `"bars"` | `"bars"`, `"wave"` ou `"ring"`. Mostrado ou escondido nas [camadas](#camadas). |
| `visualizerBars` | inteiro | `48` | De 8 a 128. |
| `glow` | booleano | `true` | Brilho que pulsa com a música. |
| `particleShape` | texto | `"lights"` | `"lights"`, `"stars"`, `"hearts"`, `"snow"` ou `"petals"`. |
| `particleAmountPercent` | inteiro | `100` | De 0 a 300. |
| `vignette` | inteiro | `0` | Cantos escuros, de 0 a 100. |
| `theme` | texto | `"default"` | Tema escolhido na janela, só como etiqueta: o visual está nos outros campos. |
| `customColors` | booleano | `false` | Usa as cores abaixo. Desligado, elas vêm da trilha. |
| `accentColor`, `backgroundColor`, `textColor` | cor | `#00a5e1`, `#003045`, `#ffffff` | Cor de destaque, topo do degradê de fundo e texto. |
| `font` | texto | a do sistema | Família da fonte. |
| `titleSizePercent` | inteiro | `100` | De 50 a 200. |
| `textOutline` | booleano | `false` | Contorno em volta do texto em vez de sombra. |
| `layers` | lista | a pilha padrão | [Camadas](#camadas), do fundo para a frente. |

### Camadas

A imagem do vídeo é uma pilha de camadas, como num editor de vídeo. A primeira fica no fundo. Cada item:

| Campo | Tipo | Padrão | O que é |
| --- | --- | --- | --- |
| `kind` | texto | obrigatório | `"background"`, `"particles"`, `"vignette"`, `"visualizer"`, `"singer"`, `"pianoRoll"`, `"lyrics"`, `"title"`, `"progress"`, `"image"` ou `"text"`. Cada uma das nove primeiras está na lista uma vez. |
| `name` | texto | o do tipo | Nome mostrado na janela. |
| `visible` | booleano | `true` | Aparece no vídeo. |
| `locked` | booleano | `false` | Não é movida, cortada nem removida na janela. |
| `opacityPercent` | inteiro | `100` | De 0 a 100. |
| `startSeconds` | número | `0` | Segundo da música em que começa. |
| `endSeconds` | número | `0` | Segundo em que termina. 0: até o fim do vídeo. |
| `offsetXPercent`, `offsetYPercent` | número | `0` | Move, em % do quadro, de -100 a 100. Só para as camadas com lugar próprio: cantor, visualizador, piano roll, letra, título, imagem e texto. |
| `scalePercent` | inteiro | `100` | De 20 a 300, em volta do centro. |
| `path` | caminho | obrigatório em `image` | A imagem. |
| `text` | texto | vazio | O que uma camada `text` diz. |
| `color` | cor | `textColor` | Cor de uma camada `text`. |

- A ordem da lista é a ordem da pilha. Um tipo embutido que a lista não cita fica escondido.
- As cores, os tamanhos e a letra de cada tipo são os campos acima, não da camada.
- Um tipo que este leitor não conhece é ignorado. No máximo 64 camadas, 55 delas de imagem e texto.
- Arquivos sem `layers` têm a pilha padrão, e as chaves das versões antigas são lidas: `singer`, `pianoRoll`, `lyrics`, `particles` e `progressBar` (booleanos) e `visualizer: "off"`. O UTAU FLOSS não as grava.
- A pilha padrão, a partir do fundo: background, particles, vignette, singer, visualizer, pianoRoll, lyrics, title, progress. Com o visualizador `"ring"`, ele fica atrás do cantor. `layers` fica de fora quando é a pilha padrão.

## Exemplo completo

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
