# Performance de OneeVorteX: diagnóstico e medições (2026-12-21 e 22)

Máquina: i7-13700K, RTX 4070 SUPER (driver 621.01), monitor 1920x1080 a 144 Hz, Windows 10.
Build medido: RelWithDebInfo (o que o setup distribui), SDK 0.13.1 com os patches 0001-0007
(e o 0008 nas medições marcadas "com"; as seções dos patches 0010 a 0013 dizem a base de cada um).
Ferramentas: PresentMon 2.6.1 (`bench/run.ps1`, `bench/stats.py`), CPU por thread
(`bench/threads.ps1`), WPR/xperf (perfil de CPU com símbolos do pdb) e logs de diagnóstico
temporários no SDK, já removidos. Os CSVs ficam em `bench/results/`.

## Otimização implementada: patch 0008 do SDK (escala 3 a ~59 FPS)

`patches/0008-gpu-d3d12-skip-transfers-under-rectangles-a-draw-ove.patch`

**Problema.** O jogo renderiza cada frame em três tiles com MSAA 2×. Antes de cada tile ele
faz um clear desenhando um único retângulo numa visão 4× MSAA da mesma EDRAM. O SDK copiava
todo o depth e a cor do 2× para o 4× (um "transfer") pouco antes de o clear apagar tudo. Em
escala 3 isso custava ~2,6 ms de GPU por frame. Os contadores temporários mostraram que todos
os draws em 4× tinham esse estado: rectangle list, 3 vértices, depth/stencil ALWAYS+REPLACE,
escrita total, blend ONE/ZERO.

**Solução.** Quando um draw é um único retângulo, o SDK executa o vertex shader na CPU (o
mesmo interpretador do `draw_extent_estimator`) e calcula os pixels que ele cobre com todas
as amostras, depois de viewport, clipping de profundidade e scissors, menos 1 pixel de margem.
A cópia dessa área é pulada se todos os render targets vinculados forem escritos por completo
nela:
- depth e stencil substituídos com ALWAYS;
- todos os componentes de cor, sem blend;
- sem alpha test, alpha to coverage ou kill no pixel shader;
- sem culling nem user clip planes.

O que não é provado coberto continua sendo copiado, usando o mesmo mecanismo de cutout que os
resolve clears já usavam. A otimização só fica ativa no D3D12 e com
`async_shader_compilation = false`, que é o padrão do projeto; com compilação assíncrona, o
draw poderia ser descartado depois das cópias. O setting
`gpu.xenos.skip_transfers_under_overwriting_rectangles = false` desliga.

**Medições** (escala 3, bilinear, sem FXAA, aniso 16×, RTV):

| Cena | Variante | FPS | GPU p50 | frames > 20 ms |
|---|---|---|---|---|
| Demonstração 3D, 40 s, 3 rodadas intercaladas | sem | 51,9 / 52,6 / 53,0 | 18,7–18,9 ms | 184 / 145 / 57 |
| | **com** | **59,0 / 59,0 / 59,2** | **16,0–16,4 ms** | 7 / 23 / 17 |
| Combate das estacas, 60 s | sem (DoF desligado) | 51,7 | 18,9 ms | 433 |
| | **com (DoF ligado)** | **58,9** | **16,5 ms** | 77 |

**Validação.** A imagem no combate, com depth of field ligado, foi conferida pelo usuário sem
defeitos. Os outros estágios ainda não foram conferidos. O patch aplica limpo sobre o 0007 e
reproduz a mesma árvore; o SDK instalado em `tools/rexglue-src/out/install` foi atualizado.

## Otimização implementada: patch 0010 do SDK (modo Ecstasy)

`patches/0010-gpu-d3d12-reload-only-the-resolved-rows-of-scaled-te.patch`

**Problema.** No Ecstasy, o blur copia cada tile para a memória e o lê de volta várias vezes.
Cada cópia (resolve) cobre um terço de uma textura 1280x720, mas invalidava a textura inteira,
e o SDK a recarregava toda. Contagem por frame, com logs temporários:

| | Normal | Ecstasy |
|---|---|---|
| Resolves | 30 | 52 |
| Carregamentos de textura | 9-12 | 21-24 |
| Da mesma textura, no mesmo frame | 2-5 | 11-14 |

**Solução.** Só os resolves escrevem no buffer escalado. O cache de texturas guarda os últimos 64
e recarrega apenas as linhas de tiles 32x32 que eles tocaram desde o último carregamento. Vale
para texturas 2D tiled de um nível, sem compressão e a partir de 32 bits por bloco, em que essas
linhas são contíguas (conferido com a fórmula de endereço; com 8 e 16 bits não são). Qualquer
outro caso recarrega tudo. `gpu.xenos.partial_resolved_texture_reload = false` desliga.

**Medição.** Uma DLL temporária alternou a otimização a cada 4 s na mesma cena, em escala 3, com
depth of field desligado. São 79 pares de trechos vizinhos, com mediana de 3,3 ms a menos:

| Ecstasy | GPU sem | GPU com | FPS sem → com |
|---|---|---|---|
| Parada | 18,9 ms | 16,7 ms | ~52 → ~60 |
| Trechos pesados | ~26 ms | ~22 ms | ~38 → ~46 |

O usuário não viu diferença na imagem durante a alternância.

**Testado e descartado.** A correção de depth of field (patch 0003) copia o depth do tile a cada
resolve de cor: 25 a 34 cópias por frame no Ecstasy, e só 3 são lidas. Pular as repetidas com o
depth intacto eliminou só 6, porque cada passe limpa o depth de novo, e economizou 0,3 a 0,4 ms.
Não compensou o código a mais. O patch 0013 resolveu isso de outra forma.

## Otimização implementada: patch 0011 do SDK (Ecstasy com inimigos)

`patches/0011-gpu-d3d12-skip-stencil-bit-draws-in-areas-cleared-to.patch`

**Problema.** Com inimigos na tela, o Ecstasy faz um passe a mais em cada tile: salva cor e depth
da cena, desenha parte dos inimigos em outro buffer, restaura a cena e compõe. As cópias de tile
vão de 45 para 60 por frame, e os clears em 4x MSAA voltam para 2x até 14 vezes. Placas NVIDIA não
escrevem stencil pelo pixel shader, então cada volta são 10 draws do tile inteiro: 8 de stencil,
1 de depth e 1 de cor. Numa captura do PIX, os 8 de stencil depois dos clears escreveram zero
amostras, porque o jogo limpa o stencil com 0. Eles eram ~70% do tempo de cada grupo.

**Solução.** Se o draw anterior comprovadamente sobrescreveu a área com stencil 0 (a mesma prova do
patch 0008), os 8 draws não são feitos nela. O clear do stencil e as cópias de depth e cor não
mudam. `gpu.xenos.skip_transfers_under_overwriting_rectangles = false` também desliga.

**Medição.** Alternância a cada 4 s na mesma cena, em escala 3, já com o patch 0010 (medianas de
pares vizinhos com a mesma quantidade de clears por frame):

| Ecstasy | Pares | GPU sem | GPU com | FPS sem → com |
|---|---|---|---|---|
| Sem inimigos (10 clears) | 7 | 17,0 ms | 15,9 ms | ~59 → ~59 |
| Com inimigos (14 clears) | 8 | 23,0 ms | 19,8 ms | ~43 → ~50 |

O usuário não viu diferença na imagem durante a alternância.

## Otimização implementada: patch 0012 do SDK (clears no lugar de cópias)

`patches/0012-gpu-d3d12-clear-instead-of-transferring-what-the-tit.patch`

**Problema.** Depois do 0011 ainda sobravam, por clear, um draw de depth, um de cor e uma cópia do
depth de host, todos do tile inteiro, para levar de 4x a 2x um valor constante.

**Solução.** A prova do patch 0008 agora também informa os valores escritos, quando são certos:
depth 0 ou 1, stencil 0 e cor constante (o pixel shader é interpretado na CPU). Se o draw seguinte
assume a mesma EDRAM em 2x, as linhas de tiles limpas recebem um clear de hardware com os mesmos
bits. O resto continua sendo copiado.

**Medição.** Alternância a cada 4 s, em escala 3, já com os patches 0010 e 0011 (medianas):

| Ecstasy | Pares | GPU sem | GPU com | FPS sem → com |
|---|---|---|---|---|
| Sem inimigos | 11 | 15,8 ms | 14,7 ms | ~59 → ~59 |
| Com inimigos | 16 | 19,7 ms | 17,8 ms | ~51 → ~56 |

O usuário não viu diferença na imagem durante a alternância.

## Otimização implementada: patch 0013 do SDK (cópias de depth que ninguém lê)

`patches/0013-gpu-d3d12-copy-tiled-depth-only-at-the-last-resolve-.patch`

**Problema.** A correção do patch 0003 guardava o depth do tile a cada resolve de cor, até 11 vezes
por tile no Ecstasy. Só a última cópia de cada tile é lida: 3 de 27 por frame com inimigos.

**Solução.** O SDK lembra em qual resolve cada tile terminou nos últimos 120 frames e só copia
nesses pontos, ou depois de todos eles. Se um tile termina antes de qualquer ponto recente (um
efeito acabou), ele usa por um frame o depth do frame anterior.
`gpu.xenos.tiled_depth_resolve_fix_last_only = false` desliga.

**Medição.** Alternância a cada 4 s, em escala 3, já com os patches 0010 a 0012 (medianas):

| Ecstasy | Pares | GPU sem | GPU com | FPS sem → com |
|---|---|---|---|---|
| Passes sem inimigos (21 cópias) | 7 | 15,0 ms | 13,3 ms | ~59 → ~59 |
| Com inimigos (27 cópias) | 32 | 17,3 ms | 16,1 ms | ~58 → ~60 |

O caso do depth do frame anterior ocorreu em 33 de 22.110 tiles, ou 11 frames em 2 minutos, e o
usuário não viu diferença na imagem.

**Resultado acumulado no Ecstasy com inimigos.** De ~26 ms e ~38 FPS para ~16 ms e ~60 FPS. As
cenas variam entre as gravações, então o total é aproximado; cada passo foi medido em separado.

## Diagnóstico: em combate o gargalo é a GPU, por causa da escala de resolução

O mesmo trecho de combate (área das estacas, muitos inimigos), 60 s cada, tela cheia, vsync
ligado, FSR + FXAA extreme:

| resolution_scale | interno   | FPS médio | frametime p50 / p99 | frames > 20 ms | GPU busy p50 / p99 |
|------------------|-----------|-----------|---------------------|----------------|--------------------|
| 2                | 2560x1440 | **59,4**  | 16,8 / 18,9 ms      | 12             | **9,3 / 11,4 ms**  |
| 3                | 3840x2160 | 50,4      | 19,5 / 25,6 ms      | 928            | 19,5 / 25,0 ms     |

- A escala 3 custa 2,1 vezes a GPU da escala 2, para 2,25 vezes mais pixels: o custo é quase
  todo proporcional ao número de pixels.
- Num monitor 1080p, a escala 3 é supersampling de 4x: a GPU desenha 4 pixels para cada pixel
  da tela. Nos combates pesados ela fica a 100% (~158 W) e o jogo inteiro desacelera junto (o
  Guest FPS do overlay F3 também cai para ~50).
- A escala 2 já fica acima de 1080p e mantém 60 FPS com cerca de 40% de folga na GPU.

## Escala 3: configurações testadas (mesmo combate, 60 s cada, uma mudança por vez)

| Configuração | FPS | GPU p50 | frames > 20 ms |
|---|---|---|---|
| Original (FXAA extreme, FSR, aniso 16×, RTV) | 50,4 | 19,5 ms | 928 |
| FXAA → nenhum | 52,3 | 18,9 ms | 246 |
| + FSR → bilinear | 51,7 | 18,9 ms | 433 |
| + aniso 16× → 4× | 51,9 | 19,0 ms | 328 |
| + RTV → ROV | 41,2 | 23,3 ms | 2421 |

Os efeitos de apresentação e o filtro anisotrópico, juntos, custam menos de 1 ms. O ROV é 4 ms
mais lento no NVIDIA. Configuração que ficou: FXAA desligado, bilinear, aniso 16×, RTV. O FXAA
saiu porque não acrescenta nada sobre o supersampling de 4×; o anisotrópico voltou para 16×,
já que não custa nada.

## Escala 3: captura de um frame com o PIX (combate cheio, 45 FPS)

O frame ocupa 21,3 ms de GPU, somando os intervalos EOP a EOP de `bench/results/pix/events.csv`.
O tempo por evento é aproximado: trabalho que se sobrepõe fica com o evento que termina primeiro.

Cada draw foi classificado pelo modo como recebe seus parâmetros:
- Os draws do jogo recebem constant buffers (`SetGraphicsRootConstantBufferView`, em
  `command_processor.cpp`).
- As cópias de render target do SDK (transfers da EDRAM, `render_target_cache.cpp:3999`) recebem
  root constants e desenham 6 vértices por retângulo.
- Trocar de root signature desfaz os bindings, então a classificação não se mistura.

| Trabalho | Eventos | Tempo | % |
|---|---|---|---|
| **Transfers de render target do SDK** (6 vértices, ~0,6 tela 4K cada) | 130 | **5,4 ms** | 25% |
| **Compute do SDK** (resolves, cópias da EDRAM, carga de texturas) | 71 | **4,7 ms** | 22% |
| Draws do jogo | 5289 | 9,3 ms | 44% |
| Barriers, cópias de buffer e clears | ~1260 | 1,8 ms | 9% |

- Os transfers executam o pixel shader o equivalente a 81 telas 4K por frame, e o custo cresce
  com o quadrado da escala. Eles vêm de como o jogo usa a EDRAM: renderiza 1280x720 em três
  tiles com MSAA 2x e depois monta o frame em 1x sobre a mesma EDRAM (descrito em
  `HandleTiledDepthResolveFix`). A cada troca de formato ou de MSAA na mesma região, o caminho
  RTV copia o conteúdo antigo para o novo render target.
- Os dispatches com 1,04 M de invocações têm o tamanho de um resolve 4K inteiro com 8 pixels por
  thread. Os de 5,9 M batem com a área dos transfers (0,71 tela). Os dois tipos escalam com a
  resolução.
- Cerca de metade da GPU em escala 3 é emulação da EDRAM pelo SDK, não conteúdo do jogo. É aí que
  dá para otimizar sem mudar a imagem: evitar os transfers cujo conteúdo é apagado ou
  sobrescrito por inteiro antes de ser lido. O patch 0008 faz isso para os clears dos tiles. As
  cópias 4× → 2× depois de cada clear continuam, porque levam os valores limpos de volta.
- O ROV evita os transfers, mas neste NVIDIA ficou 4 ms mais lento no total.

## Achados descartados com medição

| Suspeita | Teste | Resultado |
|---|---|---|
| DRED (`gpu.d3d12.dred`) | 3 execuções com e 3 sem, na cena de attract | GPU 7,8-8,7 ms sem contra 7,9-8,3 ms com; sem diferença mensurável |
| Patch de mips (`generate_missing_mips`) | log de recargas de textura por segundo no combate | 0 a 1 textura com mips refeitos por segundo; custo desprezível |
| "Vsync desligando sozinho" | log no presenter + G-SYNC desligado | o jogo sempre pede `Present(1)`. O SyncInterval 0 no PresentMon era o G-SYNC agindo em Independent Flip |
| Modo de apresentação (Independent Flip x janela) | gravações em tela cheia e em janela; print do usuário | em janela a GPU também chegou a 100% (~53 FPS, visto no overlay do Afterburner, não gravado). A única gravação em janela pegou um trecho leve (6,1 ms), então ela sozinha não decide |

## CPU: tem folga, nada para corrigir agora

- Em combate o processo usa cerca de 1,0 a 1,5 núcleo. A thread mais ocupada fica em 50-85% de
  um núcleo e a thread que processa os comandos da GPU em 22-29%.
- Perfil WPR (80 s de combate): cerca de 54% da CPU do jogo é o runtime D3D do próprio jogo
  esperando em loop a GPU consumir o ring buffer (`sub_824033D8` -> `sub_82407448`, mais
  `__savegprlr_29`/`__restgprlr_29`). No Xenon esse loop pausa com `db16cyc`, que o codegen
  traduz como nada (16 instruções em 2 funções no jogo inteiro).
  É espera, não trabalho: o frame acaba quando a GPU termina, não importa a velocidade do loop.
  Por isso `-O3`, AVX e LTO não melhorariam o FPS.
- O restante do perfil: driver NVIDIA 7%, runtime de GPU do SDK ~6,5%, contadores de perf do SDK
  (`IncrementCounter`) 1,7%, matemática vetorial exata (`MultiplyAddFull`) 1,6%. Essa matemática
  é a correção dos NaN e deve continuar como está.
- O jogo recarrega cerca de 840 texturas por segundo (14 por frame), provavelmente texturas que
  ele reescreve a cada frame. É um custo secundário; não foi investigado a fundo.

## Recomendações, por impacto e risco

1. **Usar a escala 2 em monitores 1080p** (sem código, sem risco). É uma troca de qualidade, não
   uma otimização: perde-se a nitidez do supersampling de 4x. Mede-se 59,4 contra 50,4 FPS e
   p99 de 18,9 contra 25,6 ms. O launcher poderia sugerir a escala pela resolução do monitor:
   `ceil(altura do monitor / 720)`, ou seja, 2 para 1080p/1440p e 3 para 2160p.
2. **FSR e FXAA**: medidos em escala 3, custam juntos menos de 1 ms. Não há ganho relevante em
   desligá-los.
3. **`_mm_pause` no loop de espera da GPU** (hook local em `0x82407464`, risco baixo). Libera o
   outro thread do mesmo núcleo físico (hyperthreading) e reduz consumo, mas não muda o FPS nem
   o tempo de CPU que o Windows mostra. Só vale se aparecer gargalo de CPU em máquinas mais
   fracas.
4. **DLLs do SDK em Release** (-O3, sem Tracy e sem contadores de perf). Ganho de CPU estimado
   em poucos %, não medido. Exige migrar a pasta do jogo e mudar o `OneeVorteXSetup.cs`. Baixa
   prioridade, porque a CPU não é o gargalo.
5. **LTO/PGO e flags de ISA (AVX2/FMA)**: não recomendados. O gargalo é a GPU, o LTO não
   atravessa as DLLs do SDK, e FMA sem `-ffp-contract=off` mudaria o arredondamento do PowerPC.

## Estado deixado na máquina

- `onechanbara.toml`: `gpu.d3d12.dred = false` (sem efeito medido; o único TDR foi em 07/12).
  A cópia `onechanbara.toml.bench-backup` é anterior às mudanças feitas no launcher (escala,
  janela). Não restaure o arquivo inteiro; só a linha do `dred` importa.
- NVIDIA app: o perfil do jogo foi trocado para "Taxa de atualização fixa" durante o teste. Pode
  voltar a G-SYNC: com escala 2 o VRR é inofensivo, e com quedas abaixo de 60 ele ajuda.
- `tools/rexglue-src`: o patch 0008 virou um commit no branch local, e os logs de diagnóstico
  foram removidos. Os patches 0009 a 0013 também são commits lá. A pasta do jogo e o SDK
  instalado têm a DLL com todos. A mudança de DRED
  que já estava sem commit (`d3d12_provider.cpp`, `d3d12_settings.h`) continua sem commit.
- `onechanbara.toml` está com `present_effect = 'bilinear'` e `swap_post_effect = 'none'` (eram
  FSR e FXAA extreme; a cópia anterior está em `onechanbara.toml.pre-fxaa`).
- O PIX 2612.15 foi instalado, e o Modo de desenvolvedor do Windows foi ligado para a análise.
  Os dois podem ser removidos ou desligados.

## Limitações

- Uma máquina só, um trecho de combate, **uma execução por escala** (o plano era 3). Por blocos
  de 5 s, a escala 2 ficou em 8,8-9,9 ms e a escala 3 em 18,6-20,4 ms durante toda a gravação,
  sem trechos leves no meio. A carga do combate varia muito com a cena (de 2 mil a 5 mil draw
  calls por frame no overlay F3), então faltam mais execuções para fechar a margem de erro.
  GPUs mais fracas não foram testadas.
- O patch 0008 foi medido em 3+3 rodadas no modo demonstração e em uma rodada no combate. A
  imagem só foi conferida no combate das estacas; os demais estágios ainda não.
- O patch 0010 foi medido em uma gravação de 7 minutos, em um estágio, com a alternância
  automática. As cenas pesadas variam entre trechos vizinhos, então o ganho delas é aproximado.
- Os números de CPU do WPR são aproximados (o próprio WPR consome CPU enquanto grava).
