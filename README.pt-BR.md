# UTAU FLOSS

[English](README.md) | **Português (Brasil)**

**UTAU FLOSS** é um sintetizador vocal livre e de código aberto (FLOSS, *Free/Libre and Open Source Software*), feito nativamente para Linux e macOS em **C++20** e **Qt 6**, em homenagem à [interface clássica do UTAU](https://utau2008.xrea.jp/) e ao seu fluxo de trabalho.

> Iniciado em **2018** e parado no tempo por anos, este projeto está sendo retomado e reconstruído do zero com ferramentas modernas de Linux, sem perder as raízes do UTAU clássico.

## Recursos

- **Fluxo de trabalho do UTAU clássico e piano roll:**
  - Barra de ferramentas compacta em 2 linhas, piano roll acelerado por OpenGL, cursor de reprodução que segue o clique e o arraste, e seleção múltipla com edição em lote e histórico completo de desfazer/refazer.
  - **Pitch e expressão:** desenho livre de pitch no Mode1, pontos de controle de pitch no Mode2 (`PBS`/`PBW`/`PBY`/`PBM`) com portamento automático entre as notas, envelope de volume (`p1..p5`, `v1..v5`) desenhado sobre as notas e os botões clássicos de envelope: `ACPT` (grava nas notas o preutterance, o overlap e o STP em uso), `P2P3` e `P1P4` (crossfades), `OPT` (tamanho dos crossfades proporcional às notas, dentro do que o `oto.ini` permite) e `RESET` (volta tudo ao automático). O menu `Crossfade` define tamanhos (maior, menor, fixo, porcentagem) e formas de envelope, e a lane `Crossfade` mostra os pontos de envelope de cada transição. Os botões e o menu agem nas notas selecionadas quando há duas ou mais e, caso contrário, na camada inteira.
  - **Vibrato:** vibrato no estilo do OpenUtau (duração, período, profundidade, fade in/out, fase, desvio) e mais o **Volume Link**, que faz o volume acompanhar o vibrato. O vibrato é desenhado na curva de pitch exatamente como é renderizado.
  - **Lanes de parâmetros (rodapé):** Intensidade, Velocidade, Modulação, Envelope, PitchBend (traço livre e suave), **Crossfade** (arraste para mudar o tamanho de cada transição, mostrado em ms, sem poluir as notas) e flags do resampler (`g`, `B`, `T`, `A`, `W`, `F`, `C` etc.). O seletor de lane fica no rodapé, junto das lanes.
  - **Lane Fonemas:** o UTAU FLOSS encontra as vogais e consoantes de cada amostra (pelo áudio, pelo alias e pelo `oto.ini`) e as mostra embaixo das notas. Arraste a ponta de uma consoante ou do começo de uma vogal para deixar aquele som mais longo ou mais curto (25% a 400%) sem esticar os outros, como faria o consonant velocity. A vogal continua no tempo. Com várias notas selecionadas, todas mudam juntas; o botão direito oferece valores fixos, e os knobs `Consoante` e `Vogal` do inspetor guardam os mesmos números. Resamplers externos têm uma única velocidade para toda a região fixa, então recebem só a duração total.
  - **Navegação:** `Ctrl` + roda do mouse (ou pinça) dá zoom horizontal, `Alt` + roda muda a altura das linhas das notas e do teclado, `Shift` + roda rola para os lados.
  - **Minimapa:** uma visão geral acima do piano roll com as notas de todas as camadas visíveis, o trecho na tela e o cursor de reprodução. Clique ou arraste para se mover e arraste as laterais da caixa para dar zoom (`Exibir -> Minimapa` esconde).
  - **Letra pelo teclado:** `Enter` edita a nota selecionada, `Tab` / `Shift+Tab` passam para a próxima / anterior, e o campo `Letra` mostra a letra de toda a seleção para edição em lote. Ao digitar, aparecem sugestões de aliases do `oto.ini` (kana ou romaji); `V` lista todos os aliases relacionados à nota selecionada.
  - **Aliases:** as entradas do `oto.ini` que cantam cada nota (inclusive as transições VC) aparecem embaixo dela, com o arquivo da amostra na dica e no inspetor (`Exibir -> Aliases sob as notas`).
  - **Inspetor de notas:** knobs e caixas numéricas para todos os valores de cada nota, com o preutterance, o overlap e o STP em uso.
- **Camadas de arranjo multitrilha:**
  - Várias camadas de arranjo com prévia das notas fantasma, botões Mute/Solo/Fantasma, reordenação por arraste, opacidade, clique no quadrado de cor para recolorir a camada e controles de volume e pan estéreo no botão direito.
  - Todas as camadas e suas configurações são salvas no arquivo `.ust`, e desfazer/refazer cobre o projeto inteiro (todas as camadas, tempo, flags e configurações das camadas).
- **Compatibilidade com voicebanks, `.ust` e phonemizer:**
  - Decodificação automática de **Shift-JIS (CP932) / UTF-8** via `iconv`.
  - Importação e exportação de `.ust` e **importação de `.ustx` do OpenUtau** (menu `Arquivo`): cada parte vocal vira uma camada, com notas, letra, tempo, pontos de pitch e vibrato (Volume Link incluído). O que o `.ust` não comporta (mudanças de tempo, curvas de expressão, cantor) é listado em um relatório após a importação.
  - Leitura recursiva de `oto.ini`, tabelas de frequência `.frq`, editor de `prefix.map` (`Ferramentas -> Mapa de prefixos...`) e perfil do voicebank clicável (`character.txt` + `readme.txt`).
  - Phonemizer japonês embutido para **romaji / hiragana / CV / VCV**, com opção de **VCV automático** (no menu `Ferramentas`).
  - **Editor de oto** embutido, com marcadores arrastáveis na forma de onda, audição do trecho e os atalhos `Q/W/E/R/T` (segure a tecla e o marcador segue o mouse).
- **Suporte a plugins do UTAU clássico:**
  - Encontra plugins com `plugin.txt` e troca as seções `#SETTING`, `#PREV`, `#0000`.., `#NEXT`, `#DELETE` e `#INSERT` (aceita scripts e binários de Linux e plugins `.exe` de Windows via Wine). Toda execução pede confirmação antes.
- **Áudio em tempo real no Linux e motores intercambiáveis:**
  - Reprodução estéreo via `miniaudio` (PulseAudio / PipeWire / ALSA) e exportação de WAV de 16 bits mono ou estéreo.
  - O resampler **Tainah** (baseado no WORLD) é embutido no UTAU FLOSS e roda no próprio processo, sem binário nem biblioteca externa. Os resamplers clássicos **world4utau (w4u)** e **macres** são embutidos do mesmo jeito: rodam em memória, em paralelo, e não gravam arquivos de análise junto do voicebank. Também há um resampler **TD-PSOLA** embutido. O **wavtool-yawu** é o wavtool padrão. Resamplers e wavtools externos do UTAU clássico também são aceitos. O Tainah nivela o volume entre as amostras; a flag `P` define quanto (0 a 100, padrão 86, como no world4utau).
  - As notas renderizadas ficam em cache na memória (LRU com limite de tamanho) e a análise de voz fica em cache no disco, em `~/.cache/utau-rt`, também com limite de tamanho.
  - Gravações em outras taxas de amostragem são convertidas com o **r8brain** (banda limitada, sem aliasing).
- **Ferramentas e recursos opcionais:**
  - Janela **Features**: instala ferramentas opcionais sob demanda, com verificação de checksum. Nada é baixado sem você pedir.
  - **AutoPitch:** um modelo neural desenha uma curva de pitch natural sobre as notas. Uma janela de prévia com predefinições permite suavizá-la antes de aplicar.
  - **Gerador de Harmonias:** detecta o tom e os acordes de uma camada e escreve as vozes de harmonia em novas camadas.
- **Temas e idiomas:** temas de cores do piano roll compatíveis com o UTAU Colours e com o `setting.ini` clássico, e interface em inglês, português do Brasil e japonês.
- **Configurações em abas:**
  - **Aparência:** idioma e tema de cores.
  - **Renderização:** resampler, método de F0, wavtool, esticamento máximo do PSOLA (notas mais longas passam para o Tainah) e crossfade mínimo opcional (por padrão, os crossfades seguem o overlap do `oto.ini`).
  - **Áudio:** dispositivo de saída e pré-buffer de reprodução.
  - **Editor:** tempo e flags padrão, audição ao clicar, tamanho do histórico de desfazer e intervalo do salvamento automático.
  - **Caminhos:** pasta de cantores.
  - **Avançado:** limites de cache na memória e no disco.

## Segurança

- Os arquivos temporários (de troca com resampler, wavtool e plugins) ficam em uma pasta privada por processo (`0700`), removida ao sair, para que outros usuários não possam lê-los nem trocá-los.
- As entradas do `oto.ini` não podem apontar para fora da pasta do voicebank (caminhos absolutos e `..` são rejeitados).
- Arquivos `.frq` e projetos `.ustx` têm o tamanho verificado antes da leitura, para que arquivos corrompidos ou maliciosos não causem estouros nem esgotem a memória.
- Plugins do UTAU só são carregados das pastas de plugins do app e do usuário, nunca de um voicebank, e cada execução precisa da confirmação do usuário.

## Arquitetura

- `src/core/`: modelos, leitor/gravador de `.ust`, importador de `.ustx` (`UstxParser`, via yaml-cpp), leitor de `oto.ini`, `prefix.map`, codec de `.frq`, codificação Shift-JIS/UTF-8, phonemizer japonês, avaliação de pitch e envelope do Mode2, vibrato (`Vibrato.hpp`, compartilhado entre o renderizador e o piano roll), arquivos temporários privados (`TempFiles`) e protocolo de plugins do UTAU.
- `src/tainah/`: o motor Tainah, compilado junto do projeto como a biblioteca estática `tainah_engine` (ABI em C em `tainah.h`), sobre o vocoder WORLD em `third_party/world`.
- `src/classic/`: world4utau e macres, portados do WORLD 0.0.4 como a biblioteca estática `classic_engines` (GPL-3.0). A análise que os dois compartilham está em `world004.cpp`.
- `src/audio/`: `SynthEngine` (mixagem estéreo multitrilha e cache de notas; agendamento das notas e curvas de pitch em `SynthSchedule.cpp`, síntese da vogal reserva em `SynthFallback.cpp`), `VoicebankCache`, `Resampler` (`Tainah-rt` / world4utau / macres / TD-PSOLA / externo), `Wavtool` (`wavtool-yawu` / externo) e `AudioPlayer` (`miniaudio`).
- `src/ui/`: `MainWindow` (dividida em `MainWindow.cpp` núcleo/edição, `MainWindowSetup.cpp` menus/barra de ferramentas/layout, `MainWindowLayers.cpp` painel de camadas, `MainWindowProject.cpp` arquivos e histórico de desfazer, `MainWindowVoicebank.cpp` voicebank e oto, `MainWindowPlugins.cpp` plugins do UTAU), `PianoRollWidget` (dividido em `PianoRollPaint.cpp` desenho, `PianoRollInput.cpp` mouse/teclado, `PianoRollEnvelope.cpp` crossfades e envelopes), `OtoEditorWidget`, `SettingsDialog` e `VoicebankDialogs`.

### Estrutura do `.ust` multitrilha

A primeira camada é gravada como uma trilha clássica do UTAU, então o UTAU clássico ainda consegue abrir o arquivo. As camadas extras e as configurações de cada camada vêm depois do primeiro `[#TRACKEND]`, em seções `[#UTAURT_TRACK]` (`Index`, `Name`, `Flags`, `Volume`, `Pan`, `Color`, `Opacity`, `Muted`, `Solo`, `Visible`), cada uma seguida das notas da camada e do seu próprio `[#TRACKEND]`. Um projeto de uma só camada com as configurações padrão é salvo como um `.ust` clássico comum.

## Licença

O UTAU FLOSS é software livre: seu código próprio está sob a **GNU General Public License, versão 3 ou (a seu critério) qualquer versão posterior** (`GPL-3.0-or-later`). O texto completo está em [`LICENSE`](LICENSE). Ele não oferece absolutamente nenhuma garantia.

O programa como um todo é distribuído sob a **GPL, versão 3**, porque inclui o world4utau e o macres. As partes de terceiros mantêm suas próprias licenças, listadas abaixo; cada arquivo de código indica sua licença em uma linha SPDX ou no próprio cabeçalho. As músicas que você faz com o UTAU FLOSS são suas: a licença não se aplica a elas. Os voicebanks têm seus próprios termos.

## Créditos e licenças de terceiros

- **Tainah**, do Studio Pomar (LGPL-3.0-or-later), integrado nativamente: https://github.com/studiopomar/Tainah-rt
- **WORLD**, de M. Morise (BSD modificada): https://github.com/mmorise/World
- **world4utau**, de Ameya (GPL-3.0, veja `src/classic/LICENSE`), integrado nativamente: https://github.com/studiopomar/w4u-rt
- **macres**, de titinko, derivado do tn_fnds (GPL-3.0), integrado nativamente: https://github.com/studiopomar/macres-rt
- **libpyin** e **libgvps**, de Kanru Hua (BSD de 3 cláusulas), estimativa de F0 no macres: https://github.com/Sleepwalking
- **r8brain-free-src**, de Aleksey Vaneev (MIT), conversão de taxa de amostragem: https://github.com/avaneev/r8brain-free-src
- **wavtool-yawu**, de StarBrilliant / m13253 (`Copyright (C) 2015 StarBrilliant`, LGPL-3.0, veja `third_party/wavtool-yawu/COPYING`): https://github.com/m13253/wavtool-yawu
- **miniaudio**, de David Reid / mackron (MIT-0 / Unlicense): https://github.com/mackron/miniaudio
- **yaml-cpp**, de Jesse Beder (MIT), baixado na compilação para importar `.ustx`: https://github.com/jbeder/yaml-cpp
- **UtauV** / **OpenUtau** (MIT, Copyright (c) 2014 StAkira, veja `third_party/utauv/LICENSE`): o gerador de harmonias e o processamento do AutoPitch foram portados dele: https://github.com/emeraldsingers/UtauV
- **ONNX Runtime**, da Microsoft (MIT): só os cabeçalhos são incluídos; a biblioteca é baixada com o AutoPitch: https://github.com/microsoft/onnxruntime
- Modelo **AutoPitch Curve**, de asoqwer: não incluído, baixado a pedido; o autor não informa a licença: https://github.com/emeraldsingers/UtauV_Packages
- **UTAU Colours 2023**, de HowlingFoxRouko, baseado no **utaucolors**, de Ameya-P (apenas o formato dos temas): https://github.com/HowlingFoxRouko/UtauColours2023
- **Qt 6**, da The Qt Company (LGPL-3.0 / GPL-3.0): https://www.qt.io/
- **UTAU**, de Ameya/Ayame (inspiração para os formatos clássicos `.ust` / `oto.ini` / plugins): https://utau2008.xrea.jp/
