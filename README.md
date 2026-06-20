# Coletor Isométrico — Tarefa GB

Protótipo de jogo com **tilemap isométrico (diamond view)**. O personagem anda
sobre os tiles caminháveis, coleta todas as moedas e precisa desviar da água,
da lava e dos inimigos que se movem.

## Captura de tela

![Gameplay](docs/gameplay.png)

- Mapa isométrico **15×15** com um lago de **água** (azul) no centro.
- HUD `MOEDAS x/6` e a linha de controles.
- Cubos **dourados** = moedas, **laranja** = lava, **vermelho** = inimigos.
- O **slime magenta** é o personagem (sprite animado).

## Como compilar e rodar

### Executável já compilado (teste rápido)

Para facilitar os testes, o binário já compilado (**Windows x64**) está disponível
na **raiz do projeto**: basta executar

```
tarefa_gb.exe
```

> Esse `.exe` foi compilado nesta máquina e localiza os assets (`src/exemplo/...`)
> pelo caminho absoluto do código-fonte. Em outro computador, recompile seguindo os
> passos abaixo para garantir que as imagens e o mapa sejam encontrados.

### Pré-requisitos

- **CMake** 3.10 ou superior.
- Um **compilador C++17** (no Windows foi usado o MinGW-w64 do MSYS2 — `g++`;
  no Linux/macOS, GCC ou Clang).
- **Conexão com a internet na primeira compilação**: o CMake baixa
  automaticamente GLFW, GLM e stb_image via `FetchContent`.

### Passo a passo

1. **Gerar os arquivos de build** (só na primeira vez, ou após mudar o `CMakeLists.txt`):

   ```
   # Windows (MinGW Makefiles)
   cmake -S . -B build -G "MinGW Makefiles"

   # Linux / macOS (usa o gerador padrão do sistema)
   cmake -S . -B build
   ```

2. **Compilar** o jogo:

   ```
   cmake --build build --target tarefa_gb
   ```

3. **Executar:**

   ```
   # Windows
   build\tarefa_gb.exe

   # Linux / macOS
   ./build/tarefa_gb
   ```

> O jogo localiza os assets (`src/exemplo/...`) pelo caminho do próprio código-fonte,
> então pode ser executado de qualquer pasta sem precisar copiar imagens ou mapas.

## Controles

- **Setas** — andam nas 4 direções diagonais do losango (eixos do mapa).
- **Q / E / Z / C** — andam nas outras 4 direções (cima / direita / esquerda / baixo na tela).
- Juntas, as teclas cobrem as **8 direções** do tilemap isométrico (N, S, L, O, NE, NO, SE, SO).
- **ENTER** — reinicia quando o jogo termina.
- **ESC** — sai.

## Regras

- **Objetivo:** coletar todas as moedas (`MOEDAS x/6`).
- **Água** (tiles azuis): não é caminhável, bloqueia o passo.
- **Lava** (cubos laranja): pisar = perde.
- **Inimigos** (cubos vermelhos): se movem sozinhos; encostar = perde.
- **Rastro:** o tile de onde o personagem sai vira um tile de terra batida
  (demonstra a *troca de tile* em tempo de execução).

## Formato do arquivo de configuração (`src/exemplo/mapa.tmap`)

Tudo é lido por tokens separados por espaço/quebra de linha — **sem comentários
dentro do arquivo** (o parser é simples de propósito). A ordem é fixa:

```
terrain.png 9 9          <- tileset: arquivo, colunas, linhas
15 15                    <- mapa: largura, altura
<15 linhas x 15 ids>     <- matriz de tiles (0..80)
WALK 4 11 30 46 54       <- quantos ids caminháveis e quais são
PLAYER 2 7               <- posição inicial do jogador (col linha)
COINS 6 ...              <- nº de moedas + pares (col linha)
LAVA 3 ...               <- nº de lavas + pares (col linha)
ENEMIES 3 ...            <- nº de inimigos + (col linha eixo direção)
```

- O `eixo` do inimigo: `0` = anda na coluna, `1` = anda na linha; `direção` é `+1`/`-1`.
- As linhas são contadas **de cima para baixo** como no arquivo (o código inverte
  o eixo Y internamente para a primeira linha aparecer no topo da tela).

---

# Como o tilemap funciona (visão técnica de alto nível)

Esta seção explica as ideias centrais do código — útil para a apresentação.

## 1. Projeção isométrica em diamante (mundo → tela)

Um tilemap isométrico é só uma **matriz comum (linha × coluna)** desenhada de
forma "girada". Cada célula `(col, row)` é convertida em uma posição de tela por
[`DiamondView::computeDrawPosition`](src/DiamondView.h):

```
x = origemX + (col - row) * tw/2
y = origemY + (col + row) * th/2
```

A intuição: andar **+1 coluna** empurra o tile meia-largura para a direita e meia-
altura para cima; andar **+1 linha** empurra meia-largura para a esquerda e meia-
altura para cima. Isso é o que gera o formato de losango. Usamos `th = tw/2`
(altura = metade da largura), a proporção clássica do "diamond". A janela é
**800×400 (2:1)**, e o vertex shader faz `y * 2 + 1` para "desentortar" essa
proporção na tela — por isso os losangos ficam com o ângulo certo.

## 2. Um único losango reaproveitado para o mapa inteiro

Em vez de gerar geometria para cada um dos 225 tiles, criamos **um VBO com um só
losango** (4 vértices, 2 triângulos) e o reusamos. No laço de desenho, só mudamos
os *uniforms* `tx`/`ty` (a translação do tile) a cada `glDrawElements`:

```
para cada (row, col):
    computeDrawPosition(col, row) -> tx, ty
    seta uniforms tx, ty, offsetx, offsety
    desenha o mesmo losango
```

Isso segue a dica do enunciado ("preencher a grade com um retângulo transladado")
e mantém a memória de vídeo mínima.

## 3. O tileset e a escolha do tile (offset de textura)

![Tileset](src/exemplo/terrain.png)

O tileset `terrain.png` é uma grade **9×9** (81 tiles, índices 0..80). Cada id da
matriz vira uma coordenada na textura:

```
u = id % 9   (coluna no tileset)
v = id / 9   (linha no tileset)
offsetx = u * (1/9)   offsety = v * (1/9)
```

O *fragment shader* soma esse `offset` à coordenada UV do losango, então **o mesmo
losango mostra qualquer tile** só trocando dois números. Pixels com alpha baixo são
descartados (`discard`), o que dá o recorte transparente entre os losangos.

## 4. A matriz do mapa e a caminhabilidade

[`TileMap`](src/TileMap.h) guarda a grade como um **vetor 1D** com indexação
`map[col + row * largura]`. Ao carregar, as linhas são invertidas no eixo Y para
a primeira linha do arquivo aparecer no topo.

A regra de andar usa uma **tabela de lookup** `g_walkable[id]` (vetor de `bool`
indexado pelo id do tile), preenchida pela lista `WALK` do arquivo. `isWalkable`
só libera o passo se o tile estiver dentro do mapa **e** marcado como caminhável —
é exatamente isso que impede de pisar na água.

## 5. Personagem: sprite animado por offset (mesma técnica dos tiles)

![Spritesheet do personagem](src/exemplo/personagem.png)

`personagem.png` é um spritesheet de **4 quadros lado a lado**. Reusamos o shader
dos tiles: o quadro atual é escolhido pelo tempo

```
frame = (tempo / 0.18) % 4
offsetx = frame * (1/4)
```

e aplicado no `offsetx` — exatamente a animação de sprite do Módulo 5. O resultado
é o "pulinho" (squash/stretch) do slime. O personagem é desenhado num retângulo
"em pé" centralizado na base do tile, por cima do mapa.

## 6. Ordem de desenho e profundidade

1. **Mapa**: desenhado com *depth test* ligado, do fundo para a frente.
2. **Objetos** (moedas, lava, inimigos) e **personagem**: desenhados com *depth
   test desligado*, então aparecem sempre por cima do terreno. Os cubinhos
   isométricos reusam uma só geometria e mudam só a cor (3 faces com brilhos
   diferentes para dar volume 3D).
3. **HUD (texto)**: por último, usando uma projeção **ortográfica** em pixels e uma
   minifonte 5×7 desenhada bit a bit.

## 7. Loop do jogo (init → eventos → draw)

- **init:** carrega `mapa.tmap` (tileset, matriz, tiles caminháveis e objetos),
  cria shaders, VBO/VAO e texturas.
- **eventos:** lê teclado (8 direções, um passo por toque via *latch*), move os
  inimigos a cada 0,5 s, resolve coleta de moeda / morte por lava ou inimigo / vitória.
- **draw:** limpa a tela, desenha mapa → objetos → personagem → HUD, troca os buffers.
