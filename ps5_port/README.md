# Silent Hill Decomp — port nativo para PS5

Esta camada gera títulos nativos para PS5 desbloqueado usando o decomp atual,
PsyCross, SDL2 e o SDK público PS5 OpenGL. Nenhuma imagem de disco, arquivo do
jogo ou material proprietário é incluído.

## Perfis de vídeo

A partir da r22, uma instalação permite selecionar **1080p, 1440p ou 2160p,
a 60 ou 120 Hz**, na linha `Resolution` das opções gráficas. Use esquerda/direita
até `2160p_60Hz_(Reabrir)` para 4K/60, feche o aplicativo pelo menu do PS5 e
abra-o novamente. A seleção é gravada em `display.cfg` no diretório de dados;
`Save_failed` indica falha de escrita. A seleção não altera o contexto em uso.
O rodapé das opções distingue modo ativo e seleção pendente. A r23 registra
em `[VIDEO-REAL]` as dimensões internas, apresentação, drawable SDL e superfície
EGL, além do modo aceito pelo SDK após apresentar o primeiro quadro. Isso não
mede o sinal HDMI: uma tela 1080p pode receber a imagem 4K reduzida pelo console.

O ZIP de atualização mantém **PPSA98547**, preservando a instalação e os saves. Os perfis
abaixo ainda definem o modo padrão e o ID ao compilar instalações separadas;
eles não são mais necessários para trocar o modo de uma instalação r22.
Quando `/data/SilentHill/` permite gravação, os perfis compartilham os dados.
Caso contrário, o aplicativo usa `/download0/`.

`Render Scale` ajusta a resolução interna em relação à saída selecionada.
Use 100% para renderização interna correspondente a 4K; um valor menor reduz
somente o render. A frequência selecionada é nominal: não certifica a taxa
HDMI negociada nem 60/120 fps sustentados em gameplay.

| Perfil | Saída/render | Meta de gameplay | Title ID |
| --- | --- | --- | --- |
| `2160p60` | 3840×2160, 60 Hz | 60 fps | PPSA98542 |
| `2160p120` | 3840×2160, 120 Hz | 120 fps | PPSA98543 |
| `1440p60` | 2560×1440, 60 Hz | 60 fps | PPSA98544 |
| `1440p120` | 2560×1440, 120 Hz | 120 fps | PPSA98545 |
| `1080p60` | 1920×1080, 60 Hz | 60 fps | PPSA98546 |
| `1080p120` | 1920×1080, 120 Hz | 120 fps | PPSA98547 |

Os modos 120 Hz são experimentais. O gameplay pode executar a 120 fps porque o
upstream já possui temporização de alta frequência; cenas roteirizadas e certos
menus continuam limitados a 60 para não quebrar animação, áudio e scripts. A TV,
a porta HDMI e a configuração do PS5 também precisam aceitar 120 Hz.

## Dependências

- checkout atual de `ps5-native-app-boilerplate`;
- Payload SDK público para PS5;
- checkout do `ps5-opengl` e SDK com `eglSetDisplayModePS5`/`eglSetDisplayRefreshPS5`;
- SDL2 PS5 com os três patches abaixo, compilado com o mesmo perfil padrão do jogo;
- prefixo PacBrew contendo OpenAL e libjpeg reais;
- CMake, Ninja, Python 3, LLVM/Clang 18 e Git no host.

O build rejeita automaticamente uma combinação OpenGL/SDL de resolução ou
frequência diferente. Isso evita um `eboot` que compila, mas falha ao criar o
drawable no console.

## Ambiente

```bash
export PS5_NATIVE_TEMPLATE=/caminho/ps5-native-app-boilerplate
export PS5_PAYLOAD_SDK=/caminho/ps5-payload-sdk
export PS5_OPENGL_SOURCE=/caminho/ps5-opengl
export PS5_PACBREW_PREFIX=/caminho/pacbrew/target/user/homebrew

# Estrutura opcional para selecionar automaticamente GL e SDL por perfil:
export PS5_PROFILES_ROOT=/caminho/perfis
# $PS5_PROFILES_ROOT/2160p60/gl
# $PS5_PROFILES_ROOT/2160p60/sdl
# $PS5_PROFILES_ROOT/1080p120/gl
# $PS5_PROFILES_ROOT/1080p120/sdl
```

Também é possível informar diretamente `PS5_OPENGL_PREFIX` e
`PS5_SDL_PREFIX`. Nesse caso, ambos precisam pertencer ao perfil escolhido.

Para gerar SDL2 com o SDK de modos dinâmicos, aplique, nesta ordem, na raiz
do checkout do PS5 OpenGL (use caminhos absolutos até os patches deste projeto):

1. `SDL2-runtime-display.patch` (com `git apply --unidiff-zero`);
2. `SDL2-native-audio.patch`;
3. `SDL2-selected-display.patch`.

Recompile SDL2 em uma pasta nova. O executável exige o símbolo
`SDL_PS5SelectedDisplayVersion`; um SDL antigo não satisfaz o link.
Defina
`SH_PS5_DISPLAY_WIDTH`, `SH_PS5_DISPLAY_HEIGHT` e
`SH_PS5_DISPLAY_FPS` para o mesmo perfil do jogo; o builder agora grava essa
seleção no receipt e valida o perfil que foi compilado.

## Ícone, fundo e tema do menu

Para montar uma cópia com a sua apresentação, prepare estes quatro arquivos em uma pasta privada, fora do repositório e da pasta de build.

| Arquivo | Uso no PS5 | Formato |
| --- | --- | --- |
| `icon0.png` | Ícone do jogo | PNG de 512 × 512 |
| `pic0.dds` | Fundo ao selecionar o jogo | DDS BC7 UNORM DX10 de 3840 × 2160, um nível |
| `pic1.dds` | Fundo ao abrir o jogo | Mesmo formato de `pic0.dds`. A mesma imagem pode ser usada nos dois arquivos |
| `snd0.at9` | Música ao selecionar o jogo | ATRAC9 em RIFF com loop a 48 kHz, até 2 MiB |

```bash
PS5_PRESENTATION_DIR=/caminho/privado/sce_sys ./ps5_port/package.sh 1080p120
```

O empacotador valida os quatro arquivos e os inclui na pasta do título e no ZIP. A imagem exFAT gerada a partir dessa pasta também contém a apresentação. Mantenha os originais em privado e distribua somente mídias que tenha autorização para compartilhar.

## Compilar e empacotar

O padrão é 4K/60:

```bash
./ps5_port/package.sh
```

Um perfil específico:

```bash
./ps5_port/package.sh 1080p120
```

Todos os seis perfis:

```bash
./ps5_port/package-all-profiles.sh
```

Os pacotes ficam em `dist/<perfil>/SilentHill-PS5-<perfil>-<TITLE_ID>.zip`.
O heap do título é de 1 GiB. O jogo inicializa o vídeo na thread principal
do aplicativo e usa o driver SDL nativo do PS5 para saída de áudio.

O ZIP contém a pasta pronta para copiar. Para quem usa imagens exFAT, o
empacotador também gera esse formato a partir da pasta:

```bash
python3 -m pip install -e /caminho/MkPFS
./ps5_port/package-exfat.sh 1080p120
```

O resultado fica em `dist/1080p120/PPSA98547.exfat`. Copie somente esse arquivo
para `/data/homebrew/` ou para a pasta `homebrew` da unidade USB monitorada pelo
ShadowMountPlus. Remova qualquer pasta ou outra imagem com o mesmo Title ID dos
caminhos monitorados, pois duas cópias podem fazer o launcher montar a saída
errada. A imagem mantém `eboot.bin`, `sce_module/libc.prx` e `sce_sys/param.json`
na raiz.

## Instalação e dados do jogo

Extraia o ZIP e coloque o arquivo `.bin` do seu disco original em
`PPSA.../gamedata/`. Por exemplo, no perfil 1080p/120 o caminho é
`PPSA98547/gamedata/Silent Hill (USA).bin`. O port também procura o disco
existente em `/data/SilentHill/gamedata/` quando o console permite leitura.
Mantenha seus saves e sua imagem de disco ao trocar de versão.

Copie a pasta extraída para o mesmo local de aplicativos em pasta que você já
usa no console. Deixe apenas uma cópia do mesmo Title ID nos locais monitorados.
O port verifica se o disco está disponível antes de abrir o
renderizador 3D. Se a pasta estiver vazia, o aplicativo usa a saída de vídeo
do console para exibir as instruções. Para voltar ao menu, feche o aplicativo
pelo botão PS. Copie o `.bin` e abra o jogo novamente.

## r24 em teste no PS5

A r23 falhou antes da notificação no console. A r24 é uma candidata em código.
A chamada de notificação vem logo após a tentativa de gravar o cabeçalho,
antes do diagnóstico. Um aviso pode ser recusado pelo sistema. Verifique
também a última sessão de `boot.log` nas duas pastas de dados.

- `Silent Hill r24: main entered` confirma a gravação do cabeçalho.
- `[IO]` indica o resultado da abertura e da escrita nativas.
- `[CAIXA]` indica se o diário está disponível. Ele usa escrita posicionada
  somente no início e no retorno da apresentação de cada quadro. O diário
  pode ser desativado sem encerrar o jogo.
- `[BOOT] diagnostico concluido` marca a passagem para os recursos do jogo.
  O driver mantém seus canais originais. Preserve também o arquivo
  `/download0/ps5-opengl.log` se existir.

A r24 remove do gravador o mapeamento compartilhado, a sincronização
por `msync` e o redirecionamento dos canais do processo. A comparação dos
pacotes r22 e r23 apontou uma importação adicional de `msync`. Ainda falta
confirmar no console qual mudança afetou a abertura.

Execute `python3 ps5_port/tests/run_startup_checks.py` no Linux antes de
compilar. Para manter o ID PPSA98547, use `./ps5_port/package.sh 1080p120`.
O perfil da compilação é o padrão quando falta uma configuração válida.
Para testar 1080p/60, guarde uma cópia do `display.cfg` da pasta ativa e
grave uma linha com `1920 1080 60` nesse arquivo. Restaure a cópia após o
teste. Preserve o log antes de cada nova tentativa. Compare r22, r23 e r24
com a mesma instalação base e o mesmo modo. Só depois verifique menu,
vídeo com áudio e caminhada em InGame.

## Histórico de diagnóstico e texturas da r23

O teste r22 (`c0ff036cef52e69e75c1dffe750bfc71`) chegou a `InGame` e andou
mais antes de encerrar. Não há `[CRASH]` ou `[SAIDA]`. A última amostra, aos
121057 ms, quadro 5687, fica antes de `SDL_GL_SwapWindow`. Ela não prova que
essa chamada causou o encerramento. Na mesma sessão o usuário salvou 2160p/60,
mas a sessão iniciou em 1080p/120 e não há nova abertura no arquivo recebido.

Alterações concretas:

- A proteção de envios de textura de 8 KiB também cobre `glTexImage3D` e
  `glTexSubImage3D`, incluindo arrays. `pool_layer_store` enviava cada camada
  RG8 256×256 (128 KiB) numa chamada que escapava do wrapper 2D. Preserva
  alinhamento, pitch, altura de imagem, skips, offsets e a semântica de PBO.
- Uploads de VRAM passam a isolar e restaurar unidade de textura, binding,
  PBO e pixel-store. Assim não sobrescrevem o binding deixado por outro passe
  nem leem uma imagem compacta usando o pitch de outro subsistema.
- `boot.log` agora recebe stdout/stderr do driver gráfico depois do `main`,
  mensagens SDL, KHR_debug quando disponível e erros GL consultados por quadro.
  Erros `eglSwapBuffers` transmitidos pelo SDL são registrados após o swap.
- Uma região de 128 KiB no próprio log guarda 256 registros com checksum,
  sequência, tempo, quadro, estado, mapa, sala, posição de Harry e BEGIN/RETURN
  das operações monitoradas. Usa mapeamento compartilhado; se indisponível,
  recorre a escrita nativa dos limites de quadro/swap, com aviso explícito.
  A amostra de 250 ms e o tratamento de sinais continuam como camadas adicionais.
- O registro por nó vazio da OT foi reduzido; não descarta todo o histórico
  por percorrer milhares de buckets vazios. Estado gráfico e vídeo real têm
  periodicidade limitada, erros repetidos têm limites. Não há `glFinish` por draw.

`BEGIN` sem `RETURN` delimita a última chamada iniciada, não a causa: a GPU
trabalha de forma assíncrona. Encerramento pelo sistema pode não entregar sinal
capturável. Mapeamento compartilhado melhora a sobrevivência dos registros à
morte do processo, não garante persistência contra queda de energia. Somente
o teste no PS5 pode confirmar a correção dos gráficos e a estabilidade ao andar.

Para interpretar e ordenar o anel, descartando registros interrompidos:

```bash
python3 ps5_port/analyze_log.py /caminho/boot.log
python3 ps5_port/tests/run_r23_checks.py \
  --egl-include /caminho/headers/EGL-e-GL --sdl-include /caminho/SDL/include
```

O teste atual usa o gravador com SIGABRT, SIGKILL, falhas de reserva, escrita
parcial, falhas de rotação e de amostragem. Confere os 256 registros de
apresentação, o checksum e a ordem de inicialização.
Mesa OpenGL real + ASan/UBSan confere os bytes RG8 de arrays com múltiplas camadas,
pitch/alinhamento/skips, offsets e linhas maiores que 8 KiB. Confere também
VRAM com estado anterior deliberadamente diferente. São testes de contrato em
computador, não certificação do driver do PS5 nem da ABI de sinais do console.

O ZIP r23 contém os quatro arquivos de atualização do mesmo `PPSA98547`.
Mescle as pastas com o jogo fechado, substituindo os arquivos. Mantenha BIN,
configuração, saves, ícone, fundo e tema existentes. Confirme a primeira linha
`Silent Hill r23: main entered`. Para 4K, selecione `2160p_60Hz`, feche o jogo
pelo menu PS e abra de novo; mantenha Render Scale em 100%. Envie o `boot.log`
inteiro depois do teste — as últimas linhas sozinhas não incluem a caixa de
registros no começo do arquivo.

## Correções e teste r22

O teste do usuário confirmou música, FMV e entrada no gameplay na r21, mas
houve encerramento ao mover Harry e corrupção no menu. O log chegou ao estado
`InGame`, sem captura fatal; a última amostra ficou no desenho `OT0`. Isso não
identifica a instrução que causou o encerramento no console.

Foi encontrado um erro reproduzível em `GR_BindVertexBuffer`: vincular um VAO
não restaura `GL_ARRAY_BUFFER`. O código configurava os atributos e enviava os
vértices usando o buffer deixado pelo desenho anterior. A correção vincula
explicitamente o VBO correspondente antes das duas operações, preservando
buffers de vídeos/menus e a alternância dos buffers da cena. Um teste com Mesa
OpenGL real falha na função antiga e passa na corrigida: 12 lotes alternados,
todos os atributos conferidos e dados do buffer de overlay preservados.
O cache de scissor também é invalidado quando a limpeza das barras o desativa.
Esses defeitos são candidatos para os sintomas relatados; o teste local não
prova que todo bug gráfico ou o crash de movimento foi eliminado no PS5.

`PcConfig_ReadLines` agora trata `ENOENT` como configuração nova, permitindo
salvar a primeira alteração. Outros erros de leitura/alocação continuam
abortando sem sobrescrever o arquivo existente. Linhas e comentários são
preservados, inclusive quando o arquivo termina sem quebra de linha.

A escolha de vídeo é persistida por escrita nativa em arquivo temporário,
`fsync` e rename; somente uma gravação bem-sucedida muda a seleção exibida.
SDL recebe o modo antes de inicializar EGL. Os seis modos foram verificados
com o SDL e o adaptador reais, simulando apenas a fronteira EGL: dimensões da
janela, refresh solicitado, rejeição de resize ao vivo e fallback de hint inválida.
Isso não substitui a validação HDMI e de desempenho no console.

Os marcos em memória distinguem leitura dos pacotes OT, upload de vértices,
lotes e `glDrawArrays`. Corrupção do canário do buffer passa a gerar alerta.
Amostras continuam sendo observações, não um motivo de crash comprovado.

```bash
python3 ps5_port/tests/run_r22_checks.py \
  --egl-include /caminho/headers/EGL-e-GL \
  --sdl-include /caminho/SDL/include
cmake -S ps5_port/tests/display -B /tmp/sh-display-check \
  -DSDL_SOURCE=/caminho/SDL -DPS5_GL_SOURCE=/caminho/ps5-opengl \
  -DPS5_GL_PREFIX=/caminho/SDK
cmake --build /tmp/sh-display-check --parallel 6
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 /tmp/sh-display-check/display-contract
```

O ZIP de atualização r22 contém somente `PPSA98547/eboot.bin`, `trace.sym`,
`sce_sys/param.json` e `PS5_BUILD_INFO.txt`. Mescle com a instalação existente;
não substitui BIN, imagens, tema, configurações ou saves. Confirme
`Silent Hill r22: main entered` no log. Ainda precisa de teste no console:
menu sem corrupção, movimentação contínua e seleção 2160p/60 após reabrir.

## Áudio e menus na r21

A r20 passou pelo vídeo de abertura, mas o usuário relatou silêncio em todo o
jogo, letras/gráficos incorretos e encerramento ao interagir com as opções.
O último marco foi `OptionScreen`; não houve captura de sinal fatal, portanto
não há uma instrução de crash confirmada para esse menu.

Foi confirmado que a integração SDL2 estava compilada com `SDL_AUDIO=OFF`.
A r21 requer `SDL_AUDIO_DRIVER_PS5`, inclui o import nativo `libSceAudioOut.prx`
e seleciona SPU authentic + SDL estéreo. O mix PSX continua em 44,1 kHz;
o SDL converte para os 48 kHz exigidos pelo driver nativo. Os modos de áudio
exclusivos de PC não são aplicados no console. O arquivo de configuração do
usuário permanece preservado. `[AUDIO]` registra driver, estado, erro e
contadores após `SpuInit` e após a FMV, fora da callback de áudio.

Após aplicar `SDL2-runtime-display.patch`, aplique também
`ps5_port/SDL2-native-audio.patch` na raiz do checkout do PS5 OpenGL e recompile
o SDL em uma pasta de saída nova. O verificador rejeita o SDL antigo sem áudio.

Os envios 2D grandes por memória de CPU agora são divididos em trechos de até
8192 bytes também para fontes, menus e substituições de texturas. A alocação
é separada do envio; largura de linha, alinhamento, offsets e nível mip são
preservados. Envios por PBO, texturas de outros tipos e envios pequenos mantêm
sua chamada original. Esta medida estende o caminho que viabilizou a FMV;
não é prova de que toda corrupção gráfica tem a mesma causa.

A cópia inicial de recursos usava símbolos POSIX que o PsyCross implementa
para memory cards do PS1. Ela agora usa descritores e leitura/escrita nativos
do PS5, publica apenas cópias completas e preserva arquivos já existentes.
Isso corrige o mecanismo de instalação dos recursos, sem substituir saves,
configurações ou fontes personalizadas.

As opções registram entrada do controle, retorno da ação e persistência.
Fontes, texturas, opções e configuração também entram no rastreamento de
chamadas. A causa exata do encerramento no menu ainda precisa ser confirmada
no console: esta revisão contém correções e um diagnóstico mais preciso,
não uma garantia de que esse crash foi eliminado.

Validação realizada sem ROM e sem PS5:

- `run_menu_checks.py`: 12 transferências conferidas byte a byte, incluindo
  fontes largas, RGB com padding, formatos compactados por pixel, offsets e
  restauração do estado; cópia de recursos com escritas parciais, falhas de
  leitura/escrita/sync, fallback de rename e preservação de arquivos existentes.
- Contrato de áudio: core SDL e driver PS5 reais, apenas `sceAudioOut` simulado;
  mix 44,1 kHz convertido para 48 kHz estéreo, oito buffers com sinal,
  encerramento do dispositivo e falha de abertura verificados.
- Teste de FMV: 30 reproduções sintéticas com STR/MDEC, XA e falhas injetadas.
- Testes de host com AddressSanitizer/UndefinedBehaviorSanitizer; compilação
  nativa e verificações de SELF, segmentos ELF e correspondência de símbolos.

```bash
python3 ps5_port/tests/run_menu_checks.py
python3 ps5_port/tests/run_fmv_smoke.py --sdl-include /caminho/SDL/include
cmake -S ps5_port/tests/audio -B /tmp/sh-audio-check -DSDL_SOURCE=/caminho/SDL
cmake --build /tmp/sh-audio-check --parallel 6
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 /tmp/sh-audio-check/audio-contract
```

O ZIP de atualização r21 contém somente `PPSA98547/eboot.bin`, `trace.sym`,
`sce_sys/param.json` e `PS5_BUILD_INFO.txt`. Mescle com a instalação existente.
O ID permanece `PPSA98547`, a versão é `01.000.021` e o novo log começa com
`Silent Hill r21: main entered`. O usuário confirmou áudio na r21 e entrada
no gameplay; as pendências gráficas e de movimento motivaram a r22. Taxas de
60/120 fps estáveis não foram medidas.

## Envio dos quadros de vídeo na r20

O log da r19 confirmou abertura da BIN, compilação dos shaders, decodificação
de um quadro STR de 320×208 e quatro quadros no pré-carregamento. O último
marco foi `FMV: enviar pixels`, antes do envio RGB24 inteiro à textura. Sem
um sinal fatal registrado, isso delimita a região da falha e não comprova
a instrução nem a causa interna no driver.

No PS5, a r20 converte os pixels para RGBA8 na CPU, mantém o quadro convertido
em memória e envia faixas de até 8192 bytes. O limite acompanha os envios
já usados nas texturas PSX do port. Um quadro 320×208 usa 35 transferências,
com até 7680 bytes cada. Não há alteração de resolução, perfil ou Title ID.

Antes de enviar, o código desassocia qualquer pixel-unpack buffer e zera os
deslocamentos de linhas e pixels. Esses estados são restaurados também em
caso de erro. Falhas informadas por OpenGL interrompem a reprodução, liberam
a fila de áudio e devolvem erro ao jogo, sem desenhar um quadro parcial.

O primeiro quadro registra cada faixa antes e depois da chamada ao driver.
O marco `FMV: envio RGBA concluido` confirma o retorno de todas as faixas;
`FMV: primeiro quadro apresentado` confirma o retorno da apresentação.
Encerramentos sem sinal continuam sujeitos às limitações descritas abaixo.

O teste de FMV executa o leitor STR e o decodificador MDEC reais com setores
sintéticos, sem arquivos do jogo. Ele cobre 30 reproduções com áudio XA e
mudanças entre 320×208, 16×16, 1024×512 e 32×16. Verifica os bytes RGBA, alfa,
linhas finais, passos RGB ímpares, limite de cada transferência, reutilização
da textura, restauração do PBO e estados unpack. Injeta falhas de alocação
e envio OpenGL, confere limpeza e recuperação na reprodução seguinte.
AddressSanitizer e UndefinedBehaviorSanitizer verificam memória e operações
no host. As chamadas de GPU são simuladas; o teste não reproduz o driver
do PS5 e não confirma a correção do crash no console.

O ZIP de atualização inclui somente `PPSA98547/eboot.bin`, `trace.sym`,
`sce_sys/param.json` e `PS5_BUILD_INFO.txt`. Mescle a pasta com a instalação
existente, mantendo imagens, tema, BIN, configurações e saves. O log deve
começar com `Silent Hill r20: main entered`.

## Inicialização de vídeo da r19

O relatório da r18 chegou ao arquivo 2053, a abertura americana
`C1_20670`, dentro de `FMV_Play`. Não houve sinal fatal registrado.
A última amostra antecedeu a entrada em `PlayFromBin`, portanto ela
delimita a investigação sem comprovar a instrução que falhou.

A r19 chama diretamente o leitor de vídeo da BIN no PS5. A busca por AVI
foi retirada desse caminho porque o adaptador PS5 sempre rejeita esse
formato. As mensagens de FMV e MDEC agora entram em `boot.log` mesmo
quando o log opcional do PC está desativado.

O estado de áudio com `std::vector` usa reinicialização C++ e preserva
o gerenciamento da memória. O leitor valida as dimensões do quadro
antes de reservar ou decodificar pixels, e atualiza o contexto quando
as dimensões mudam. Falhas informadas pelos shaders interrompem a
preparação do vídeo e devolvem o controle ao estado do jogo.

Os registros `[ETAPA]` são gravados imediatamente na abertura, nos
shaders e na primeira leitura, decodificação e apresentação do vídeo.
As amostras e o histórico continuam durante a reprodução.

O teste abaixo usa o código real de FMV/MDEC, setores STR sintéticos
e substitutos para GPU, controle e saída de áudio. Ele verifica disco
ausente, índice inválido, falha de shader, repetição de 30 vídeos com
áudio XA, mudança de dimensões, limite de quadros e dimensões inválidas.
AddressSanitizer e UndefinedBehaviorSanitizer verificam o processo no host.
Ele não valida o driver gráfico nem a reprodução no console.

```bash
python3 ps5_port/tests/run_fmv_smoke.py --sdl-include /caminho/SDL/include
```

## Relatório de falha

Na r17, o teste de acesso criava um arquivo vazio e a abertura seguinte
usava a função de cartão de memória do PS1. A r18 grava a identificação
da versão e fecha o arquivo antes de iniciar o monitor. O empacotamento
verifica se o gravador evita os nomes reservados pelo emulador.

Procure `[IO] Escrita nativa do PS5 confirmada`. Se a abertura ou a escrita
nativa falhar, o aplicativo usa a biblioteca padrão para as etapas normais
e desativa a captura de sinais. O aviso aparece no mesmo arquivo. Se as
duas pastas recusarem o cabeçalho, uma notificação informa a falha.

A atualização de diagnóstico requer o `eboot.bin` e o `trace.sym` da mesma
compilação na raiz do título. Preserve os dados pessoais e os demais arquivos.
O mapa de funções inclui um identificador de 32 caracteres e uma verificação
CRC32. Se faltar ou não corresponder, o registro continua com endereços brutos.

Envie somente `/data/SilentHill/boot.log` após a falha. Se o aplicativo tiver
sido aberto novamente, a execução anterior fica em `boot.previous.log`.
Quando a raiz usada for `/download0/`, procure os mesmos nomes nessa pasta.
A primeira linha identifica a revisão. Quando disponível, a segunda é uma
amostra atualizada a cada 250 ms de atividade. Se a rotação falhar, a
sessão nova é acrescentada ao final, sem sobrescrever a anterior. Nesse
caso procure a última ocorrência do marcador da revisão instalada.

- `[CRASH]` identifica um sinal fatal recebido pelo processo. `si_addr` é o
  endereço informado pelo sistema e pode ser diferente da instrução executada.
- `[PC]` registra duas interpretações do contexto de CPU. O layout FreeBSD do
  SDK e o deslocamento 224 observado em outro firmware podem divergir. Os
  nomes são candidatos dentro de intervalos conhecidos do executável.
- `[PILHA]` mostra chamadas ainda ativas nos módulos instrumentados da
  thread principal. A exceção pode ter ocorrido em outra thread. Funções
  embutidas pelo compilador e chamadas externas podem não aparecer.
- `[HISTORICO]` guarda até 64 marcos recentes. A ordem é dada por `#`, e
  `a` e `b` seguem a descrição da operação. O registro de rotina é limitado
  a 12 mil linhas de estado e progresso por sessão.
- `[SEM PROGRESSO]` indica cinco segundos sem um novo marco e registra o
  histórico da espera. O monitor não encerra o jogo. `[RETOMADA]` indica
  que voltou a haver atividade.
- `[ASSERT]`, `[ALERTA]`, `[ABORT]` e `[SAIDA]` registram condições
  observadas pelo aplicativo. Um índice fora da tabela de estados dispara
  um aborto identificado antes de qualquer chamada por ponteiro inválido.

Se o sistema encerrar o processo sem entregar um sinal, ou se a escrita
falhar, pode faltar o bloco final. Nesse caso o último marco só indica até
onde foi possível observar a execução. O monitor não é um depurador da GPU.

Se o console tiver dificuldade em listar a pasta, use o nome `disc.bin`
para a imagem BIN de setores de 2352 bytes do seu disco. O título tenta abrir
esse nome diretamente e lê a região do arquivo.

## Validação no console

Teste cada perfil por pelo menos 15 minutos em três situações: rua com neblina,
interior com inimigos e uma FMV com áudio. Ative `show_fps` e
`enable_debug_log` no `config.cfg` para registrar média, pior frame e etapas de
render. Se 4K/120 não sustentar 120, compare primeiro `1440p120` e depois
`1080p120`; para estabilidade geral, `2160p60` é o perfil de referência.
