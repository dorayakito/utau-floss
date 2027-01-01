# Funcionalidades do UTAU FLOSS e onde estão no código

O que o programa faz, por assunto, com o arquivo onde começar a ler. A explicação para quem usa está no site (`site/tudo.html`); aqui o foco é achar o código.

**Ao criar, mudar ou remover uma funcionalidade, atualize este arquivo no mesmo commit.**

## Como o código é dividido

| Pasta | O que tem | Depende de |
|---|---|---|
| `src/core` | Modelos, formatos de arquivo, letras, fonemizadores, ferramentas. Sem interface. | |
| `src/engines` | Motores de síntese em processo: Tainah e os clássicos (world4utau, macres). | |
| `src/audio` | Renderização, resamplers, wavtool, efeitos, reprodução, análise de áudio. | core, engines |
| `src/ui` | Interface em Qt 6. | core, audio |
| `src/update` | Busca e instalação de versões novas. | |

Cada `src/<pasta>` tem o seu `CMakeLists.txt` (`src/update` é compilado junto com a interface). `src/main.cpp` é a entrada.

Dentro de `src/ui`: `mainwindow/` (a janela principal, um arquivo por assunto, todos da classe `MainWindow`), `pianoroll/`, `dialogs/`, `widgets/`, `showcase/`, `fx/` (efeitos) e `app/` (serviços: estilo, tradução, MIDI, celular, Discord).

## Projeto, notas e edição

| Funcionalidade | Onde |
|---|---|
| Modelo do projeto, das camadas e das notas | `core/model/Models.hpp` |
| Desfazer e refazer (instantâneos do projeto inteiro) | `core/model/ProjectHistory.*` |
| Tempo e andamento (ticks e segundos) | `core/model/TempoMap.*` |
| Piano roll: estado e API do widget | `ui/pianoroll/PianoRollWidget.*` |
| Desenho da grade, teclado e notas | `ui/pianoroll/PianoRollPaint.cpp` |
| Clique do mouse, ferramentas (seta, lápis, borracha, faca) e menu da grade | `ui/pianoroll/PianoRollInput.cpp` |
| Arrastar e soltar | `ui/pianoroll/PianoRollDrag.cpp` |
| Zoom, roda, gestos e teclado | `ui/pianoroll/PianoRollNavigation.cpp` |
| Mover, redimensionar, copiar e colar notas | `ui/pianoroll/PianoRollNoteEdit.cpp` |
| Pincéis (vibrato, pitch) | `ui/pianoroll/PianoRollBrushes.cpp` |
| Menu do botão direito na nota | `ui/mainwindow/MainWindowNoteMenu.cpp` |
| Painel da nota (knobs) | `ui/mainwindow/MainWindowInspector.cpp`, `ui/widgets/InspectorControls.*` |
| Menus e atalhos | `ui/mainwindow/MainWindowMenus.cpp` |
| Barras de ferramentas | `ui/mainwindow/MainWindowToolBar.cpp`, `ui/widgets/ToolBarControls.*` |
| Busca de comandos (Ctrl+K) | `ui/dialogs/CommandPalette.*` |
| Minimapa | `ui/pianoroll/MinimapWidget.*` |
| Arranjo: régua, camadas, cantor, fonemizador, volume, pan, instrumental | `ui/pianoroll/ArrangementWidget.*`, `ArrangementPaint.cpp`, `ArrangementInput.cpp`, `ui/mainwindow/MainWindowArrangement.cpp` |
| Blocos do arranjo: mover, copiar, colar, apagar | `core/tools/Phrases.*` |
| Tela inicial e projetos recentes | `ui/widgets/StartPage.*` |
| Arrastar arquivos para a janela | `ui/mainwindow/MainWindowDrop.cpp` |

## Letra e fonemizadores

| Funcionalidade | Onde |
|---|---|
| Editar a letra na nota, sugestões de alias | `ui/pianoroll/PianoRollLyricEdit.cpp` |
| Conversões de letra (kana, romaji, pinyin, hanzi) | `core/lyrics/LyricText.*`, `JapanesePhonemizer.*` |
| Estilo de letra por tipo de banco (CV, VCV) | `core/lyrics/LyricStyle.*` |
| Fonemizadores em arquivo de texto | `core/lyrics/Phonemizer.*`; formato em `docs/phonemizers.md` |
| Fonemizadores embutidos e dicionários | `resources/phonemizers/`, `resources/phonemizers.qrc` |
| Escolha do fonemizador (camada ou nota) | `ui/mainwindow/MainWindowPhonemizer.cpp` |
| Criador de fonemizadores | `ui/dialogs/PhonemizerBuilder.cpp`, aba de regras em `PhonemizerBuilderRules.cpp`, `core/lyrics/PhonemizerDraft.*` |
| Fonemas de um alias (lane Fonemas) | `core/lyrics/Phonemes.*`, `ui/pianoroll/PianoRollPhonemes.cpp` |

## Pitch, vibrato, envelopes, lanes

| Funcionalidade | Onde |
|---|---|
| Curva de pitch e flags | `core/model/PitchCurve.*` |
| Pitch Mode2 (PBS, PBW, PBY, PBM) | `ui/pianoroll/PianoRollPitchPoints.cpp` |
| Pitch Mode1 e codificação para resamplers externos | `core/model/UtauPitchCodec.*` |
| Vibrato (compatível com o OpenUtau) | `core/model/Vibrato.hpp` |
| Desenho do pitch, do vibrato e dos balões | `ui/pianoroll/PianoRollPaintPitch.cpp` |
| AutoPitch (modelo neural, opcional) | `core/tools/AutoPitch.*`, `core/tools/OnnxModel.*`, `ui/dialogs/AutoPitchDialog.*` |
| Botões ACPT, P2P3, P1P4, OPT e crossfades | `audio/engine/CrossfadeTools.*`, `ui/mainwindow/MainWindowEnvelopes.cpp` |
| Envelope no piano roll | `ui/pianoroll/PianoRollEnvelope.cpp` |
| Lanes: estado e edição | `ui/pianoroll/PianoRollLanes.cpp`, `ui/mainwindow/MainWindowLanes.cpp` |
| Desenho nas lanes: à mão livre, Shift para linha reta, botão direito apaga | `core/model/CurveStroke.hpp`, `ui/pianoroll/PianoRollDrag.cpp` |
| Lanes: desenho | `ui/pianoroll/PianoRollPaintLanes.cpp` |
| Junções (emendas): análise, painel e balão | `audio/analysis/JunctionAnalysis.*`, `ui/mainwindow/MainWindowJunctions.cpp`, `ui/widgets/JunctionPanel.*`, `JunctionBalloon.*` |

## Síntese e áudio

| Funcionalidade | Onde |
|---|---|
| Renderização da música | `audio/engine/SynthEngine.*` |
| Tempo de cada nota (preutterance, overlap) | `audio/engine/SynthSchedule.cpp` |
| Fila paralela e cache de notas | `audio/engine/NoteRenderQueue.*` |
| Gravações em memória, índice do voicebank | `audio/engine/RecordingPool.*`, `VoicebankCache.*` |
| Wavtool (wavtool-yawu) | `audio/engine/Wavtool.*` |
| Interface dos resamplers, TD-PSOLA e externos | `audio/resamplers/Resampler.*` |
| Ferramentas `.exe` pelo Wine, aviso quando ele não abre | `audio/engine/ExternalTool.*`, `showWineProblem` em `ui/mainwindow/MainWindowPlayback.cpp` |
| world4utau e macres embutidos | `audio/resamplers/ClassicResamplers.cpp`, `engines/classic/` |
| Tainah (motor próprio, baseado no WORLD) | `engines/tainah/` |
| hifisampler e neural-resampler (opcionais) | `audio/resamplers/Hifisampler.*`, `NeuralResampler.*` |
| Conversão de taxa de amostragem | `audio/resamplers/RateConverter.*` |
| Reprodução (miniaudio) | `audio/playback/AudioPlayer.*` |
| Tocar, pausar, ouvir uma nota | `ui/mainwindow/MainWindowPlayback.cpp` |
| Loop, metrônomo e contagem | `ui/mainwindow/MainWindowTransport.cpp` |
| Instrumental | `audio/playback/BackingAudio.*`, `BackingLibrary.*`, `ui/mainwindow/MainWindowBacking.cpp` |
| Barra de progresso da renderização | `ui/pianoroll/RenderProgressOverlay.*` |

## Camadas e efeitos

| Funcionalidade | Onde |
|---|---|
| Camadas (mute, solo, volume, pan, cor) | `ui/mainwindow/MainWindowLayers.cpp`, `core/model/LayerColors.hpp` |
| Voicebank e fonemizador por camada | `ui/mainwindow/MainWindowLayerVoice.cpp` |
| Gerador de harmonias (opcional) | `core/tools/HarmonyGenerator.*`, `ui/dialogs/HarmonyDialog.*` |
| Efeitos do instrumental (botão FX no arranjo ou menu; salvos só na `.ufloss`) | `ui/mainwindow/MainWindowEffects.cpp`, `audio/playback/AudioPlayer.cpp` (ao tocar), `BackingAudio.cpp` (`withEffects`, exportação e vídeo) |
| Solo de camada cala os instrumentais | `core/model/Models.hpp` (`anySolo`), `ui/mainwindow/MainWindowBacking.cpp` |
| Efeitos embutidos | `audio/fx/BuiltinEffects.cpp`, `Effect.hpp`, `EffectChain.*` |
| Plugins VST3 | `audio/fx/Vst3Host.*`, varredura em processo separado em `ui/fx/Vst3Catalog.*` |
| Janela de efeitos | `ui/fx/EffectsWindow.*`, `EffectEditor.*`, `EffectWidgets.*`, `ui/mainwindow/MainWindowEffects.cpp` |

## Voicebanks

| Funcionalidade | Onde |
|---|---|
| Carregar banco, página do banco e painel lateral | `ui/mainwindow/MainWindowVoicebank.cpp` |
| Editar entradas da oto.ini (pergunta antes de apagar alias ou descartar o não salvo; cópia `oto.ini.bak` em `core/formats/OtoParser.cpp`) e gerar `.frq` | `ui/mainwindow/MainWindowOtoEdit.cpp` |
| Editor de oto sobre a onda | `ui/widgets/OtoEditorWidget.*` |
| Planilha de aliases | `ui/widgets/OtoSheet.*` |
| Leitura da oto.ini, prefix.map, `.frq` | `core/formats/OtoParser.*`, `PrefixMap.*`, `FrqFile.*` |
| Estimadores de F0 | `audio/analysis/FrqAnalysis.*` |
| Arquivos `.pmk` do TIPS (gerados aqui nos Macs com chip Apple, onde o TIPS leva um minuto por gravação) | `audio/analysis/TipsMarks.*` |
| Verificação de problemas do banco | `core/tools/BankCheck.*` |
| Instalar banco de `.zip`/`.tar.gz` (entrada não confiável) | `core/formats/Archive.*`, `ui/dialogs/VoicebankDialogs.*` |
| Retratos do cantor | `core/formats/PortraitMap.*`, `ui/mainwindow/MainWindowPortraits.cpp`, `ui/dialogs/PortraitMapDialog.*`; formato em `docs/portraits.md` |

## Arquivos, importação e exportação

| Funcionalidade | Onde |
|---|---|
| Abrir, salvar, exportar (fluxo da janela) | `ui/mainwindow/MainWindowProject.cpp` |
| `.ust` (formato congelado: campos novos só no `.ufloss`) | `core/formats/UstParser.*`, `UstWriter.*` |
| `.ufloss` | `core/formats/UflossFile.*`; mudou o formato, atualize `docs/ufloss-format*.md` e `docs/ufloss.schema.json` |
| Importar `.ustx` | `core/formats/UstxParser.*` |
| Importar MIDI, VOCALOID, CeVIO e outros | `core/formats/ProjectImport.*`, `formats/import/` |
| Exportar para outros editores | `core/formats/ProjectExport.*`, `formats/export/` |
| Exportar áudio (WAV, MP3, FFmpeg) | `ui/dialogs/ExportDialog.*`, `ExportProgressDialog.*`, `core/formats/Mp3.*`, `Ffmpeg.*`, `WavFile.*` |
| Projeto do REAPER | `core/formats/ReaperProject.*` |
| Codificação Shift-JIS | `core/formats/Encoding.*`, `Cp932.*` (tabela gerada por `scripts/make_cp932_table.py`) |
| Voz gravada vira notas (GAME, RMVPE, opcional) | `audio/analysis/VocalTranscriber.*`, `ui/mainwindow/MainWindowTranscribe.cpp`, `core/lyrics/ReferenceNotes.*` |

## Modo Showcase (vídeo da música)

| Funcionalidade | Onde |
|---|---|
| Letra, frases, espectro e comando do FFmpeg | `core/tools/Showcase.*` |
| Desenho de um quadro | `ui/showcase/ShowcaseScene.*` |
| Temas, camadas do vídeo e preferências | `ui/showcase/ShowcaseStyle.cpp` |
| Onde as escolhas são guardadas | `ui/showcase/ShowcaseFile.*` |
| Janela: montagem, reprodução, teclas | `ui/showcase/ShowcaseDialog.cpp` |
| Janela: controles de estilo e camadas | `ui/showcase/ShowcaseDialogControls.cpp` |
| Janela: prévia e linha do tempo | `ui/showcase/ShowcaseWidgets.cpp` |
| Gravar o MP4 | `ui/showcase/ShowcaseDialogExport.cpp` |
| Desfazer próprio | `ui/showcase/ShowcaseHistory.hpp` |

## Programa

| Funcionalidade | Onde |
|---|---|
| Configurações | `ui/dialogs/SettingsDialog.*` |
| Recursos opcionais (catálogo, download com SHA-256) | `ui/app/FeatureManager.*`, `ui/dialogs/FeaturesDialog.*`, `resources/features/catalog.json` |
| Resamplers e wavtools para instalar | `ui/dialogs/ResamplersDialog.*`, `resources/features/resamplers.json` |
| Plugins do UTAU clássico | `core/system/UtauPlugin.*`, `ui/mainwindow/MainWindowPlugins.cpp` |
| Temas de cores (compatível com UTAU Colours) | `core/tools/ColorTheme.*`, `ui/dialogs/ColorThemeEditor.*`, `ui/app/AppStyle.*` |
| Tradução (inglês no código, português na tabela) | `ui/app/Translator.*`, `resources/i18n/pt_BR.tsv` |
| Leitores de tela | `ui/app/AccessibleNames.*` |
| Teclado MIDI (RtMidi) | `ui/app/MidiKeyboard.*`, `ui/mainwindow/MainWindowMidi.cpp` |
| Salvamento automático e recuperação | `ui/app/Recovery.*` |
| Registro de falhas | `core/system/CrashLog.*` |
| Relatar um problema | `ui/dialogs/ReportDialog.*`, serviço em `services/bug-report/` |
| Atualizações | `update/UpdateChecker.*`, `Version.hpp`, `ui/dialogs/UpdatesPanel.*` |
| Status no Discord | `ui/app/DiscordPresence.*` |
| Interface no celular (Android) | `ui/app/PhoneSupport.*`, `PhoneDialogs.*`, `ui/mainwindow/MainWindowPhone.cpp`, `ui/pianoroll/PianoRollTouch.cpp`, `ui/widgets/PhoneMenu.*`, `NoteActionBar.*` |

## Fora do programa

| O quê | Onde |
|---|---|
| Testes (um executável por suíte) | `tests/`, lista em `tests/CMakeLists.txt` |
| Medição de desempenho dos motores | `bench/`, opção `UTAU_BUILD_BENCH` |
| Pacotes de cada sistema | `cmake/Packaging.cmake`, `packaging/` |
| CI, publicação, APK, site | `.github/workflows/` |
| Site (português no HTML, inglês em `data-en`) | `site/`, `scripts/build_site.py` |
