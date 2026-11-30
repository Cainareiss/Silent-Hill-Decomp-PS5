# Silent Hill Decomp — port nativo para PS5

Esta camada gera títulos nativos para PS5 desbloqueado usando o decomp atual,
PsyCross, SDL2 e o SDK público PS5 OpenGL. Nenhuma imagem de disco, arquivo do
jogo ou material proprietário é incluído.

## Perfis de vídeo

Cada perfil vira um título separado na tela inicial e compartilha os jogos,
configurações e saves em `/data/SilentHill/`. Assim, se 4K/120 não sustentar a
meta, basta abrir o perfil 1080p/120 ou 4K/60; não é necessário substituir o
outro título.

Dentro do jogo, `Render Scale` continua ajustável e persistente. Por exemplo,
o perfil 4K pode manter a saída da TV em 2160p, mas renderizar internamente a
50% (aproximadamente 1080p) e ampliar a imagem. A linha `Resolution` mostra o
perfil instalado e fica bloqueada, pois o drawable físico não pode ser trocado
ao vivo pelo SDL atual do PS5.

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
- checkout do `ps5-opengl` e um SDK instalado para cada perfil desejado;
- SDL2 PS5 compilado contra o mesmo perfil do SDK OpenGL;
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
O heap do título é de 1 GiB, a pilha principal de 32 MiB e OpenAL é obrigatório;
o antigo backend silencioso não participa do build.

Para uso com ShadowMountPlus, converta a pasta para uma imagem exFAT. O formato
usado no teste funcional do PS5 é uma imagem única, não um ZIP:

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

Envie a pasta `PPSA...` do perfil para `/data/homebrew/` no PS5. Coloque os
arquivos extraídos de uma cópia legítima do jogo em:

```text
/data/SilentHill/gamedata/
```

O port tenta obter acesso a `/data` pelo daemon Lapy e pelos caminhos LegacyJB
já usados pelo fork experimental. Os assets livres do port são copiados de
`/app0/assets` na primeira inicialização.

## Validação no console

Teste cada perfil por pelo menos 15 minutos em três situações: rua com neblina,
interior com inimigos e uma FMV com áudio. Ative `show_fps` e
`enable_debug_log` no `config.cfg` para registrar média, pior frame e etapas de
render. Se 4K/120 não sustentar 120, compare primeiro `1440p120` e depois
`1080p120`; para estabilidade geral, `2160p60` é o perfil de referência.
