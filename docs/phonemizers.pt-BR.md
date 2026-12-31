# Como criar um fonemizador

[English](phonemizers.md) | **Português (Brasil)**

Um fonemizador decide quais amostras do voicebank cantam cada nota. Você escreve `ka` na nota e ele escolhe entre `- ka`, `a ka`, `a k` + `ka`...

No UTAU FLOSS ele é um arquivo de texto. Não precisa programar nem compilar: edite no Bloco de Notas, TextEdit ou qualquer editor de texto, salve, e o programa já canta com as mudanças.

## Comece em 1 minuto

1. Carregue o seu voicebank.
2. Abra `Voz → Fonemizador → Novo fonemizador...`. Abre o **Criador de fonemizadores**, já com os sons do seu voicebank.
3. Dê um nome, confira as vogais e consoantes (`2. Sons`) e escolha como o voicebank foi gravado (`3. Método`).
4. Teste uma letra em `5. Teste` e aperte `OK`. Os aliases escolhidos aparecem embaixo de cada nota no piano roll.

O criador escreve o mesmo arquivo de texto que este guia explica: a aba `Texto` mostra o arquivo, e `4. Regras` mostra cada fórmula com o que ela faz em palavras. Para editar o arquivo no seu editor de texto, use `Editar este fonemizador como texto`.

Se a música estiver tocando, ela continua do mesmo ponto com a versão nova. Se houver um erro, a barra de baixo mostra o número da linha, e a última versão que funcionava continua cantando. Parando o mouse sobre o aviso, você vê todos os erros.

Para partir de um que já funciona, escolha-o no menu e clique em `Editar este fonemizador` (ou `... como texto`). Você edita uma cópia; apagando a cópia da pasta, o original volta.

O menu agrupa os fonemizadores por idioma. Os que já vêm com o programa:

| Idioma | Fonemizador | Para |
|---|---|---|
| Português (Brasil) | `PT-BR VCCV` | voicebanks BRAPA VCCV, com ligações CVVC. Lê símbolos, não ortografia: `n@U` é `n an un` |
| | `PT-BR CVC` | voicebanks BRAPA CVC |
| | `PRIZMA PT-BR` | voicebanks CVVC do método PRIZMA, como o EDDIE V3. Você escreve `An`, `e'`, `o'` ou `ã`, `é`, `ó`. Encontros viram CV + CV: `tra` é `t a` + `r a` |
| Japonês | `JA VCV + CVVC` | voicebanks japoneses VCV, CVVC e CV, em kana ou romaji |
| Inglês | `EN Arpasing` | voicebanks Arpasing em inglês, com um dicionário de 134 mil palavras |
| Francês | `FR VCCV` | voicebanks franceses VCCV (m2RUg), com dicionário |
| | `FR CVVC` | voicebanks franceses CVVC, com dicionário |
| Russo | `RU VCCV` | voicebanks russos VCCV, letras em cirílico |
| | `RU CVC` | voicebanks russos CVC, letras em cirílico |
| Polonês | `PL VCCV` | voicebanks poloneses VCCV, letras na grafia polonesa |
| Chinês | `ZH CVVC + VCV` | voicebanks chineses CVVC e VCV, em pinyin ou ideogramas |
| Árabe | `AR CVC + VCCV` | voicebanks árabes CVC+, VCCV e C+V, em arabizi ou escrita com vogais |

Para pôr o seu num idioma, escreva no começo do arquivo: `idioma = pt-BR` (um código de idioma, como `en`, `ja`, `es`). Sem isso, o nome decide: um que começa com `PT-BR`, `JA`, `EN`... vai para esse idioma, e os outros para Outros idiomas.

## O menor fonemizador possível

```
nome = CV simples

[vogais]
a e i o u

[consoantes]
b d f g k l m n p r s t

[nota]
{c}{v}
{v}
```

- `[vogais]` e `[consoantes]` dizem quais sons existem.
- `[nota]` tem as fórmulas. Em `ka`, `{c}` é `k`, `{v}` é `a`, e `{c}{v}` vira o alias `ka`.
- A nota `a` não tem consoante, então a primeira fórmula não serve e vale a segunda.

## A regra de ouro

> As fórmulas são testadas de cima para baixo. Vale a primeira em que todos os aliases existem no voicebank.

É isso que permite misturar métodos: coloque a sua preferida em cima e as alternativas embaixo. Se uma peça da fórmula estiver vazia (por exemplo, `{pv}` no começo da música, onde não há vogal anterior), essa fórmula é pulada.

## As três marcas

| Marca | Significa | Exemplo |
|---|---|---|
| `>` | depois (uma amostra, depois a outra) | `{pv} {c} > {c}{v}` canta `a k` e depois `ka` |
| <code>&#124;</code> | ou (a primeira que existir) | <code>- {c}{v} &#124; {c}{v}</code> |
| `( )` | só se existir; se não, pula | `({pv} {c}) > {c}{v}` |

Espaços contam: `{c}{v}` é `ka`, `{c} {v}` é `k a`. Copie o jeito que está na `oto.ini` do seu voicebank. O resto do texto vai para o alias como está: `- {v}`, `_{c}{v}`, `{v} R`.

Em `[nota]`, a última amostra é a que segura a vogal, e ela cai no tempo da nota. As anteriores são encaixadas antes, no fim da nota anterior. Por isso a última não pode ficar entre `( )`.

## As peças

Exemplo: a nota atual é `tras` (`t r a s`), a anterior é `pa` e a próxima é `mi`.

| Peça | O que é | No exemplo |
|---|---|---|
| `{c}` | todas as consoantes antes da vogal, juntas | `tr` |
| `{c1}` `{c2}` ... `{c9}` | a 1ª, 2ª... consoante | `t`, `r`, vazio |
| `{cl}` | a última consoante antes da vogal | `r` |
| `{ci}` `{ci1}` `{ci2}`... | as que vêm antes da última, juntas e uma a uma | `t`, `t`, vazio |
| `{v}` | a vogal | `a` |
| `{cv}` | consoantes e vogal; serve também para nota só com vogal | `tra` |
| `{f}` | tudo depois da vogal, junto | `s` |
| `{f1}` `{f2}` ... `{fl}` | o 1º, 2º... e último som depois da vogal | `s`, vazio, `s` |
| `{pv}` | vogal da nota anterior, se ela termina em vogal | `a` |
| `{pc}` | consoante final da nota anterior, se ela termina em consoante | vazio |
| `{p}` | último som da nota anterior, seja qual for | `a` |
| `{nc}` | primeira consoante da próxima nota | `m` |
| `{nv}` | vogal da próxima nota, se ela começa com vogal | vazio |
| `{n}` | primeiro som da próxima nota, seja qual for | `m` |
| `{lyric}` | o texto da nota como foi escrito | `tras` |
| `{hira}` | a sílaba em hiragana (`ka` vira `か`) | - |

As peças da nota anterior e da próxima ficam vazias quando há uma pausa no meio.

## Sons depois da vogal: `[fim]`

As fórmulas de `[fim]` funcionam igual, mas tocam depois da vogal sustentada. Servem para consoante final, ditongo e respiração:

```
[fim]
{v} {f1}
last => {v} -
```

`mar` vira `ma` e depois `a r`. Uma nota sem consoante final, antes de uma pausa, termina com `a -`. Esta seção é opcional.

## Condições

Escreva a condição antes de `=>`. Com vírgula, todas precisam valer.

| Condição | Vale quando |
|---|---|
| `first` | a nota vem depois de uma pausa (ou é a primeira) |
| `last` | a nota vem antes de uma pausa (ou é a última) |
| `f1` | existe algo em `{f1}`; serve para qualquer peça |
| `c1 = s z` | a primeira consoante é `s` ou `z` |
| `pv != i u` | a vogal anterior não é `i` nem `u` |
| `v = {pv}` | duas peças são iguais: a vogal é a mesma da nota anterior |
| `!first`, `!f1` | o contrário |

```
[nota]
first, c = k t p => - {c}{v}
```

`inicio` e `final` são iguais a `first` e `last`.

## Repetir: `( )*`

Um encontro pode ter qualquer número de consoantes. Com um `*` depois dos parênteses, o item é cantado de novo para a próxima consoante, e a próxima, até acabarem:

```
[nota]
({c1} {c2})* > {cl} {v}
```

`s t r a` vira `s t`, `t r`, `r a`. A cada vez, `{c1}` e `{c2}` andam uma consoante para a frente. Os pares que não existem no voicebank são pulados. Funciona também com `{f1}` e `{ci1}`.

## Sustentar: `+`

Uma fórmula que é só `+` não canta amostra nova: a nota anterior continua, como se esta fosse um `+`.

```
[nota]
!c, v = {pv} => +
```

## Escrever a letra do jeito normal

Sons separados por espaço são lidos como estão: `ch a` é o som `ch` e o som `a`. Letras juntas são escrita e passam por `[letras]`:

```
[letras]
ç ss = s
ch x = sh
ão = an w
```

Assim `pão` vira `p an w`. Os grupos de letras maiores têm preferência. Sem `[letras]`, o texto junto é separado pelos nomes dos sons.

As mesmas letras podem soar diferente conforme o que está em volta. `_` é a borda da palavra e `~` é uma vogal:

```
[letras]
_r = h
e_ = i
~s~ = z
am~ = a m
```

`_r` só no começo da palavra, `e_` só no fim, `~s~` só entre vogais, `am~` só antes de vogal. Vence a escrita que pede mais. Para usar um desses dois caracteres como letra, escreva `\` antes dele.

Maiúsculas podem ser sons próprios: com `E = eh`, `bE` é `b eh` e `be` continua `b e`. Uma maiúscula que não está na lista é lida como a minúscula.

Para palavras que fogem da regra, use `[palavras]`, que vale para o texto inteiro da nota:

```
[palavras]
táxi = t a k s
```

### Palavras inteiras

Uma palavra com várias sílabas se espalha pelas notas `+` seguintes, uma em cada. `chocolate`, `+`, `+`, `+` canta `cho`, `co`, `la`, `te`. Se faltarem `+`, as sílabas que sobram dividem a última nota; se sobrarem, a última sílaba é sustentada. `+~` sempre sustenta.

Uma sílaba nova começa em cada vogal de `[vogais]`, com todas as consoantes que vêm antes dela.

### Sons exatos

- Começando com `?`, a nota usa exatamente aquele alias, sem passar pelas fórmulas: `?a ka`.
- Sons entre `[ ]` depois da palavra valem no lugar da leitura: `read[r iy d]`.
- Com a linha `espaços = alias` no topo do arquivo, toda letra com espaço já é um alias. Serve para músicas japonesas escritas como `a ka`.

### Dicionário

Para línguas em que a escrita não segue regras, ponha uma lista de palavras em um arquivo dentro da pasta `dictionaries`, junto dos seus fonemizadores, e escreva o nome dele (sem `.txt`) no topo do fonemizador:

```
dicionário = minhas palavras
```

O arquivo tem uma palavra por linha, com sons que estão nas suas listas:

```
hello = hh ah l ow
world = w er l d
```

Arquivos no formato do CMUdict (`HELLO  HH AH0 L OW1`) também funcionam. As palavras que não estão lá passam por `[letras]`. Um voicebank que vem com `phonemizer.txt` pode ter o dicionário ao lado dele.

### Qualquer consoante

Um `*` em `[consoantes]` aceita como consoante qualquer outro som separado por espaço, para voicebanks com consoantes extras.

## Grupos e trocas

Um grupo dá nome a vários sons, para usar nas condições:

```
[grupos]
explosivas = p t k b d g

[nota]
c1 = explosivas => - {c}{v}
```

Uma troca muda o nome de um som só dentro do alias. Use quando o voicebank escreve o mesmo som de dois jeitos. Neste exemplo, `{pv.curta}` vira `a` quando a vogal anterior é `an`, e fica igual quando é outra:

```
[troca curta]
an = a
en = e

[nota]
({pv.curta} {c}) > {c}{v}
```

## Duração

O tempo de cada amostra vem da `oto.ini` (preutterance e overlap). Para mandar na duração, escreva `@` depois do alias:

- `({pv} {c}) @90 > {c}{v}`: a transição dura 90 ms.
- `{v} {f1} @30%`: ocupa 30% da nota.

Se a nota for curta demais, todas as transições encolhem na mesma proporção.

## Métodos prontos para copiar

### VCV

```
nome = VCV

[vogais]
a e i o u
[consoantes]
b d f g k l m n p r s t

[nota]
first => - {cv}
{pv} {cv}
{cv}

[fim]
last => {v} -
```

`ka za` → `- ka`, `a za`, `a -`

### CVVC

```
nome = CVVC

[vogais]
a e i o u
[consoantes]
b d f g k l m n p r s t

[nota]
first => (- {c}) > {cv}
({pv} {c}) > {cv}

[fim]
{v} {f1}
last => {v} -
```

`ka za` → `ka`, `a z` + `za`, `a -`

### CVC

```
nome = CVC

[vogais]
a e i o u
[consoantes]
b d f g k l m n p r s t

[nota]
first => - {cv} | {cv}
{cv}

[fim]
{v}{f1} > ({f1} {f2})
{v} {f1} > ({f1} {f2})
```

`kat` → `ka` + `at`

### VCCV (encontros de consoantes)

```
nome = VCCV

[vogais]
a e i o u
[consoantes]
b d f g k l m n p r s t

[nota]
({p} {c1}) > ({c1} {c2}) > _{c2}{v} | {c2}{v}
({p} {c1}) > {c1}{v}
first => - {v}
{p} {v}
{v}

[fim]
{v} {f1} > ({f1} {f2})
last => {v} -
```

`a tra` → `- a`, `a t` + `t r` + `_ra`, `a -`

### VCV + CVVC misturados

```
nome = VCV + CVVC

[vogais]
a e i o u
[consoantes]
b d f g k l m n p r s t

[nota]
first => - {cv}
{pv} {cv}
({pv} {c}) > {cv}

[fim]
{v} {f1}
last => {v} -
```

Se o voicebank tem `a ka`, canta VCV. Se não tem, usa `a k` + `ka`. Se também não tem `a k`, canta só `ka`.

## Onde ficam os arquivos

- Os seus: `Voz → Fonemizador → Abrir pasta de fonemizadores`. Para compartilhar, mande o `.txt`; para instalar o de alguém, coloque o arquivo nessa pasta.
- Do voicebank: se você faz voicebanks, ponha um `phonemizer.txt` na pasta principal dele. Ele aparece no menu como `Do voicebank`.

A escolha fica salva no projeto, só com o nome do arquivo. O arquivo em si não vai junto. Em `Automático`, nada muda em relação ao comportamento de sempre.

## Detalhes do arquivo

- `#` no começo da linha ou depois de um espaço inicia um comentário.
- Para usar `# > | ( ) { } = , @` dentro de um alias, ponha `\` antes: `{v} \#`.
- As seções podem ser escritas em português ou em inglês: `[vogais]`/`[vowels]`, `[consoantes]`/`[consonants]`, `[letras]`/`[letters]`, `[palavras]`/`[words]`, `[grupos]`/`[groups]`, `[troca x]`/`[map x]`, `[nota]`/`[note]`, `[fim]`/`[end]`.
- O menu só mostra os `.txt` que estão direto na pasta; `dictionaries` é para os dicionários.
- Um som pode estar nas duas listas, como o `n` do japonês: antes de vogal ele é consoante, senão é vogal.
- Salve como texto simples em UTF-8. No TextEdit do Mac: `Formatar → Converter em Texto Simples`.
- Prefixos e sufixos do `prefix.map` são aplicados sozinhos; não os escreva nas fórmulas.

## Não funcionou?

| Problema | O que olhar |
|---|---|
| Sob a nota aparece `sem alias` | O alias existe na `oto.ini` com os mesmos espaços? Algum som falta nas listas? |
| Falta a transição | Ela está entre `( )` e não existe no voicebank, ou há uma pausa entre as notas |
| Usa a fórmula errada | Outra linha mais acima também serve. Mude a ordem ou acrescente uma condição |
| Nada muda ao salvar | O arquivo aberto é o da pasta de fonemizadores? Ele está marcado no menu? |
