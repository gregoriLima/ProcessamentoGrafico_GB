#include <cstdio>
#include <cstring>

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <fstream>
#include <string>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "DiamondView.h"
#include "TileMap.h"

using namespace std;

// tamanho da janela (proporção 2:1 combina com a vista isométrica)
int g_gl_width = 800;
int g_gl_height = 400;
GLFWwindow *g_window = NULL;

// limites do espaço que o mapa vai ocupar (coordenadas do mundo)
float xi = -1.0f;
float xf = 1.0f;
float yi = -1.0f;
float yf = 1.0f;
float w = xf - xi;
float h = yf - yi;

// tamanho de cada tile no espaço do mundo
float tw = 0.0f;
float th = 0.0f;

// quantas colunas/linhas o tileset tem (lido do arquivo de configuração)
int g_tilesetCols = 9;
int g_tilesetRows = 9;
string g_tilesetFile = "terrain.png";

// fração de UV que cada tile ocupa na textura do tileset
float tileW = 0.0f;
float tileH = 0.0f;
float tileW2 = 0.0f;
float tileH2 = 0.0f;

// o personagem é desenhado com um spritesheet de 4 quadros (animação)
const int PLAYER_FRAMES = 4;
// quando o jogador sai de um tile ele troca por este tile (rastro / "troca de tile")
const int TRAIL_TILE = 54;

// vista isometrica em diamante e o mapa carregado do arquivo
DiamondView tview(xi, yi);
TileMap *tmap = NULL;

// tabela de tiles caminhaveis: g_walkable[id] == true se da pra pisar nesse tile
// é preenchida pela lista WALK do arquivo de configuracao
bool g_walkable[256];

// objetos do jogo (todas as posições vem do arquivo de configuração)
struct Coin { int c; int r; bool taken; };
struct Lava { int c; int r; };
struct EnemyState { int c; int r; int dir; int axis; }; // axis 0 = anda na coluna, 1 = anda na linha

const int MAX_COINS = 64;
const int MAX_LAVA = 64;
const int MAX_ENEMIES = 16;

Coin g_coins[MAX_COINS];
int g_numCoins = 0;
Lava g_lava[MAX_LAVA];
int g_numLava = 0;
EnemyState g_enemies[MAX_ENEMIES];
int g_numEnemies = 0;
EnemyState g_enemiesInitial[MAX_ENEMIES]; // copia para reiniciar o jogo

int g_playerStartC = 0;
int g_playerStartR = 0;
int g_playerC = 0;
int g_playerR = 0;
int g_coinsCollected = 0;

// copia da matriz original do mapa, para desfazer os rastros ao reiniciar
unsigned char *g_originalMap = NULL;

// guarda se cada tecla ja estava pressionada no frame anterior
// serve pra mover so um passo por pressionamento
struct KeyLatch {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool q = false;
    bool e = false;
    bool z = false;
    bool c = false;
    bool enter = false;
};

// estados possiveis do jogo
enum GameState {
    GAME_RUNNING,
    GAME_WON,
    GAME_LOST,
};

GameState g_state = GAME_RUNNING;

// descobre a pasta onde o .cpp esta, usando o caminho do proprio arquivo
string sourceDirectory() {
    string filePath = __FILE__;
    const size_t separator = filePath.find_last_of("\\/");
    if (separator == string::npos) {
        return string();
    }
    return filePath.substr(0, separator + 1);
}

// monta o caminho completo de um asset relativo a pasta do codigo
string sourceAssetPath(const char *relativePath) {
    return sourceDirectory() + relativePath;
}

// abre a janela e liga o OpenGL
bool initialiseOpenGL() {
    if (!glfwInit()) {
        printf("Falha ao inicializar GLFW.\n");
        return false;
    }

    // pede OpenGL no modo moderno
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    g_window = glfwCreateWindow(g_gl_width, g_gl_height, "Coletor Isometrico - Tarefa GB", NULL, NULL);
    if (g_window == NULL) {
        printf("Falha ao criar a janela OpenGL.\n");
        glfwTerminate();
        return false;
    }

    glfwMakeContextCurrent(g_window);
    glfwSwapInterval(1); // sincroniza com o monitor

    // carrega as funcoes do OpenGL pelo GLAD
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        printf("Falha ao inicializar GLAD.\n");
        glfwDestroyWindow(g_window);
        g_window = NULL;
        glfwTerminate();
        return false;
    }

    return true;
}

// compila um shader e devolve o id; se der erro mostra a mensagem
GLuint compileShader(GLenum shaderType, const char *shaderSource) {
    GLuint shader = glCreateShader(shaderType);
    glShaderSource(shader, 1, &shaderSource, NULL);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_TRUE) {
        return shader;
    }

    GLint logLength = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
    string shaderLog(static_cast<size_t>(logLength), '\0');
    glGetShaderInfoLog(shader, logLength, NULL, shaderLog.data());
    printf("Falha ao compilar shader: %s\n", shaderLog.c_str());
    glDeleteShader(shader);
    return 0;
}

// junta vertex e fragment shader num programa e devolve o id
GLuint createProgram(const char *vertexShaderSource, const char *fragmentShaderSource) {
    GLuint vertexShader = compileShader(GL_VERTEX_SHADER, vertexShaderSource);
    GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, fragmentShaderSource);
    if (vertexShader == 0 || fragmentShader == 0) {
        if (vertexShader != 0) {
            glDeleteShader(vertexShader);
        }
        if (fragmentShader != 0) {
            glDeleteShader(fragmentShader);
        }
        return 0;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint logLength = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        string programLog(static_cast<size_t>(logLength), '\0');
        glGetProgramInfoLog(program, logLength, NULL, programLog.data());
        printf("Falha ao linkar programa: %s\n", programLog.c_str());
        glDeleteProgram(program);
        program = 0;
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);
    return program;
}

// carrega uma imagem do disco e manda ela pra GPU como textura
bool loadTexture(GLuint &texture, const string &filename) {
    int imageWidth = 0;
    int imageHeight = 0;
    int channels = 0;
    unsigned char *data = stbi_load(filename.c_str(), &imageWidth, &imageHeight, &channels, 0);
    if (data == NULL) {
        printf("Falha ao carregar textura: %s\n", filename.c_str());
        return false;
    }

    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    // nao repete a textura nas bordas
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);

    // detecta se a imagem tem canal alpha (transparencia)
    const GLenum format = channels == 4 ? GL_RGBA : GL_RGB;
    glTexImage2D(GL_TEXTURE_2D, 0, format, imageWidth, imageHeight, 0, format, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D); // gera versoes menores pra distancias maiores
    stbi_image_free(data);
    return true;
}

// le o arquivo de configuracao e monta TODO o estado inicial do jogo:
// tileset, matriz de tiles, tiles caminhaveis e posicoes dos objetos
bool loadGame(const string &filename) {
    ifstream arq(filename);
    if (!arq.is_open()) {
        printf("Falha ao abrir mapa: %s\n", filename.c_str());
        return false;
    }

    // cabecalho: nome do tileset, colunas e linhas do tileset
    arq >> g_tilesetFile >> g_tilesetCols >> g_tilesetRows;

    // dimensoes do mapa
    int width = 0;
    int height = 0;
    arq >> width >> height;
    if (!arq.good() || width <= 0 || height <= 0) {
        printf("Mapa invalido: %s\n", filename.c_str());
        return false;
    }

    tmap = new TileMap(width, height, 0);
    for (int r = 0; r < height; ++r) {
        for (int c = 0; c < width; ++c) {
            int tileId = 0;
            arq >> tileId;
            if (!arq.good()) {
                printf("Mapa incompleto: %s\n", filename.c_str());
                delete tmap;
                tmap = NULL;
                return false;
            }
            // inverte a linha pra a primeira linha do arquivo ficar no topo da tela
            tmap->setTile(c, height - r - 1, static_cast<unsigned char>(tileId));
        }
    }

    string label;

    // lista de tiles caminhaveis (tudo que nao estiver aqui bloqueia o passo, ex: agua)
    for (int i = 0; i < 256; ++i) {
        g_walkable[i] = false;
    }
    arq >> label; // WALK
    int walkCount = 0;
    arq >> walkCount;
    for (int i = 0; i < walkCount; ++i) {
        int id = 0;
        arq >> id;
        if (id >= 0 && id < 256) {
            g_walkable[id] = true;
        }
    }
    g_walkable[TRAIL_TILE] = true; // o rastro sempre pode ser pisado de novo

    // posicao inicial do jogador (em coordenadas do arquivo)
    arq >> label; // PLAYER
    int pc = 0;
    int pr = 0;
    arq >> pc >> pr;
    g_playerStartC = pc;
    g_playerStartR = height - 1 - pr;

    // moedas (objetivo: coletar todas)
    arq >> label; // COINS
    arq >> g_numCoins;
    if (g_numCoins > MAX_COINS) {
        g_numCoins = MAX_COINS;
    }
    for (int i = 0; i < g_numCoins; ++i) {
        int cc = 0;
        int rr = 0;
        arq >> cc >> rr;
        g_coins[i].c = cc;
        g_coins[i].r = height - 1 - rr;
        g_coins[i].taken = false;
    }

    // lava (pisar = morrer)
    arq >> label; // LAVA
    arq >> g_numLava;
    if (g_numLava > MAX_LAVA) {
        g_numLava = MAX_LAVA;
    }
    for (int i = 0; i < g_numLava; ++i) {
        int cc = 0;
        int rr = 0;
        arq >> cc >> rr;
        g_lava[i].c = cc;
        g_lava[i].r = height - 1 - rr;
    }

    // inimigos que se movem (encostou = morreu)
    arq >> label; // ENEMIES
    arq >> g_numEnemies;
    if (g_numEnemies > MAX_ENEMIES) {
        g_numEnemies = MAX_ENEMIES;
    }
    for (int i = 0; i < g_numEnemies; ++i) {
        int cc = 0;
        int rr = 0;
        int ax = 0;
        int dr = 0;
        arq >> cc >> rr >> ax >> dr;
        g_enemies[i].c = cc;
        g_enemies[i].r = height - 1 - rr;
        g_enemies[i].axis = ax;
        g_enemies[i].dir = dr;
        g_enemiesInitial[i] = g_enemies[i];
    }

    // guarda copia do mapa original para reiniciar (desfazer rastros)
    g_originalMap = new unsigned char[width * height];
    for (int i = 0; i < width * height; ++i) {
        g_originalMap[i] = tmap->getMap()[i];
    }

    g_playerC = g_playerStartC;
    g_playerR = g_playerStartR;
    g_coinsCollected = 0;
    return true;
}

// checa se uma posicao esta dentro dos limites do mapa
bool isInsideMap(int col, int row) {
    return tmap != NULL && col >= 0 && col < tmap->getWidth() && row >= 0 && row < tmap->getHeight();
}

// so da pra pisar se estiver dentro do mapa E o tile estiver marcado como caminhavel
bool isWalkable(int col, int row) {
    if (!isInsideMap(col, row)) {
        return false;
    }
    return g_walkable[tmap->getTile(col, row)];
}

// tenta mover o jogador numa das 8 direcoes e resolve o que acontece no destino
void attemptMove(int direction) {
    if (g_state != GAME_RUNNING) {
        return;
    }

    int nextCol = g_playerC;
    int nextRow = g_playerR;
    tview.computeTileWalking(nextCol, nextRow, direction);
    if (!isWalkable(nextCol, nextRow)) {
        return; // fora do mapa ou tile bloqueado (agua)
    }

    // troca de tile: o tile de onde o jogador saiu vira um rastro
    tmap->setTile(g_playerC, g_playerR, static_cast<unsigned char>(TRAIL_TILE));
    g_playerC = nextCol;
    g_playerR = nextRow;

    // coleta de moeda
    for (int i = 0; i < g_numCoins; ++i) {
        if (!g_coins[i].taken && g_coins[i].c == nextCol && g_coins[i].r == nextRow) {
            g_coins[i].taken = true;
            g_coinsCollected = g_coinsCollected + 1;
        }
    }

    // pisou na lava?
    for (int i = 0; i < g_numLava; ++i) {
        if (g_lava[i].c == nextCol && g_lava[i].r == nextRow) {
            g_state = GAME_LOST;
            return;
        }
    }

    // venceu ao coletar todas as moedas?
    if (g_coinsCollected >= g_numCoins) {
        g_state = GAME_WON;
    }
}

// so move quando a tecla acabou de ser pressionada, nao enquanto segura
void processMovementKey(int key, bool &wasPressed, int direction) {
    const bool isPressed = glfwGetKey(g_window, key) == GLFW_PRESS;
    if (isPressed && !wasPressed) {
        attemptMove(direction);
    }
    wasPressed = isPressed;
}

// volta tudo para o estado inicial lido do arquivo
void resetGame(float &tempoAnterior) {
    g_playerC = g_playerStartC;
    g_playerR = g_playerStartR;
    g_coinsCollected = 0;
    for (int i = 0; i < g_numCoins; ++i) {
        g_coins[i].taken = false;
    }
    for (int i = 0; i < g_numEnemies; ++i) {
        g_enemies[i] = g_enemiesInitial[i];
    }
    const int total = tmap->getWidth() * tmap->getHeight();
    for (int i = 0; i < total; ++i) {
        tmap->getMap()[i] = g_originalMap[i];
    }
    g_state = GAME_RUNNING;
    tempoAnterior = static_cast<float>(glfwGetTime());
}

static const unsigned char fonte[59][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 32 espaco
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, // 33 !
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 34 "
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 35 #
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 36 $
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 37 %
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 38 &
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 39 '
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, // 40 (
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, // 41 )
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 42 *
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, // 43 +
    {0x00,0x00,0x00,0x00,0x00,0x04,0x08}, // 44 ,
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, // 45 -
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, // 46 .
    {0x01,0x02,0x04,0x04,0x04,0x08,0x10}, // 47 /
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 48 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 49 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 50 2
    {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, // 51 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 52 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 53 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 54 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 55 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 56 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // 57 9
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, // 58 :
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 59 ;
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 60 <
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 61 =
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 62 >
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, // 63 ?
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 64 @
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // 65 A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // 66 B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // 67 C
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // 68 D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // 69 E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // 70 F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}, // 71 G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // 72 H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // 73 I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // 74 J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // 75 K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // 76 L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // 77 M
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, // 78 N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // 79 O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // 80 P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // 81 Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // 82 R
    {0x0E,0x11,0x10,0x0E,0x01,0x11,0x0E}, // 83 S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // 84 T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // 85 U
    {0x11,0x11,0x11,0x11,0x0A,0x0A,0x04}, // 86 V
    {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, // 87 W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // 88 X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // 89 Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // 90 Z
};

void drawText(GLuint program, GLuint VAO, float px, float py, const char *texto,
              float cr, float cg, float cb, float escala) {
    float ox = px;
    for (int i = 0; texto[i] != '\0'; i++) {
        int c = (int)texto[i];
        if (c < 32 || c > 90) {
            ox += 6.0f * escala;
            continue;
        }
        int idx = c - 32;
        for (int linha = 0; linha < 7; linha++) {
            unsigned char bits = fonte[idx][linha];
            for (int col = 0; col < 5; col++) {
                if (bits & (0x10 >> col)) {
                    float xp = ox + col * escala;
                    float yp = py + linha * escala;
                    glm::mat4 model = glm::mat4(1.0f);
                    model = glm::translate(model, glm::vec3(xp, yp, 0.0f));
                    model = glm::scale(model, glm::vec3(escala, escala, 1.0f));
                    glUniformMatrix4fv(glGetUniformLocation(program, "model"), 1, GL_FALSE, glm::value_ptr(model));
                    glUniform4f(glGetUniformLocation(program, "cor"), cr, cg, cb, 1.0f);
                    glBindVertexArray(VAO);
                    glDrawArrays(GL_TRIANGLES, 0, 6);
                }
            }
        }
        ox += 6.0f * escala;
    }
}

// desenha um cubinho isometrico em cima de um tile (usado para moedas, lava e inimigos)
// as tres faces tem brilhos diferentes pra parecer 3D
void drawMarker(GLuint markerProgram, GLuint markerVAO, int col, int row, float red, float green, float blue) {
    float tileX = 0.0f;
    float tileY = 0.0f;
    tview.computeDrawPosition(col, row, tw, th, tileX, tileY);

    glUseProgram(markerProgram);
    glBindVertexArray(markerVAO);
    // centraliza o cubo no meio do tile
    glUniform2f(glGetUniformLocation(markerProgram, "offset"), tileX + tw * 0.5f, tileY + th * 0.5f);

    // topo: cor original
    glUniform4f(glGetUniformLocation(markerProgram, "color"), red, green, blue, 1.0f);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (void*)0);

    // face esquerda: um pouco mais escura
    glUniform4f(glGetUniformLocation(markerProgram, "color"), red * 0.6f, green * 0.6f, blue * 0.6f, 1.0f);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (void*)(6 * sizeof(unsigned int)));

    // face direita: mais escura ainda
    glUniform4f(glGetUniformLocation(markerProgram, "color"), red * 0.4f, green * 0.4f, blue * 0.4f, 1.0f);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (void*)(12 * sizeof(unsigned int)));
}

int main() {
    if (!initialiseOpenGL()) {
        return 1;
    }

    // liga teste de profundidade (coisas na frente tapam o que esta atras)
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    // liga transparencia
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // carrega todo o jogo (mapa, tiles caminhaveis e objetos) do arquivo de configuração
    const string mapPath = sourceAssetPath("exemplo/mapa.tmap");
    if (!loadGame(mapPath)) {
        glfwDestroyWindow(g_window);
        glfwTerminate();
        return 1;
    }

    // calcula o tamanho de cada tile com base no tamanho do mapa
    tw = w / static_cast<float>(tmap->getWidth());
    th = tw / 2.0f; // metade da largura, proporcao isometrica
    tileW = 1.0f / static_cast<float>(g_tilesetCols);
    tileH = 1.0f / static_cast<float>(g_tilesetRows);
    tileW2 = tileW / 2.0f;
    tileH2 = tileH / 2.0f;
    tview.setMapSize(tmap->getWidth(), tmap->getHeight());

    // textura do terreno (nome vem do arquivo de configuração)
    const string texturePath = sourceAssetPath(("exemplo/" + g_tilesetFile).c_str());
    GLuint tilesetTexture = 0;
    if (!loadTexture(tilesetTexture, texturePath)) {
        delete tmap;
        glfwDestroyWindow(g_window);
        glfwTerminate();
        return 1;
    }
    tmap->setTid(tilesetTexture);

    // textura do personagem: spritesheet com PLAYER_FRAMES quadros lado a lado
    GLuint playerTexture = 0;
    if (!loadTexture(playerTexture, sourceAssetPath("exemplo/personagem.png"))) {
        glDeleteTextures(1, &tilesetTexture);
        delete tmap;
        glfwDestroyWindow(g_window);
        glfwTerminate();
        return 1;
    }

    // shaders do tilemap: posiciona o losango no lugar certo e mostra a textura
    const char *tileVertexShader =
        "#version 330 core\n"
        "layout (location = 0) in vec2 vertex_position;\n"
        "layout (location = 1) in vec2 texture_mapping;\n"
        "out vec2 texture_coords;\n"
        "uniform float layer_z;\n"
        "uniform float tx;\n"
        "uniform float ty;\n"
        "void main() {\n"
        "  texture_coords = texture_mapping;\n"
        "  float raw_y = vertex_position.y + ty;\n"
        "  gl_Position = vec4(vertex_position.x + tx, raw_y * 2.0 + 1.0, layer_z, 1.0);\n"
        "}\n";

    const char *tileFragmentShader =
        "#version 330 core\n"
        "in vec2 texture_coords;\n"
        "uniform sampler2D sprite;\n"
        "uniform float offsetx;\n"
        "uniform float offsety;\n"
        "out vec4 frag_color;\n"
        "void main() {\n"
        "  vec4 texel = texture(sprite, vec2(texture_coords.x + offsetx, texture_coords.y + offsety));\n"
        "  if (texel.a < 0.1) {\n"
        "    discard;\n"
        "  }\n"
        "  frag_color = texel;\n"
        "}\n";

    // shaders dos cubinhos: so posiciona e pinta com uma cor solida
    const char *markerVertexShader =
        "#version 330 core\n"
        "layout (location = 0) in vec2 vertex_position;\n"
        "uniform vec2 offset;\n"
        "void main() {\n"
        "  float raw_y = vertex_position.y + offset.y;\n"
        "  gl_Position = vec4(vertex_position.x + offset.x, raw_y * 2.0 + 1.0, 0.1, 1.0);\n"
        "}\n";

    const char *markerFragmentShader =
        "#version 330 core\n"
        "uniform vec4 color;\n"
        "out vec4 frag_color;\n"
        "void main() {\n"
        "  frag_color = color;\n"
        "}\n";

    GLuint tileProgram = createProgram(tileVertexShader, tileFragmentShader);
    GLuint markerProgram = createProgram(markerVertexShader, markerFragmentShader);
    if (tileProgram == 0 || markerProgram == 0) {
        if (tileProgram != 0) {
            glDeleteProgram(tileProgram);
        }
        if (markerProgram != 0) {
            glDeleteProgram(markerProgram);
        }
        glDeleteTextures(1, &tilesetTexture);
        glDeleteTextures(1, &playerTexture);
        delete tmap;
        glfwDestroyWindow(g_window);
        glfwTerminate();
        return 1;
    }

    // forma de losango de cada tile (4 pontos: cima, direita, baixo, esquerda)
    // cada vértice tem posicao XY e coordenada UV pra textura
    const float tileVertices[] = {
        0.0f,      th * 0.5f, 0.0f,   tileH2,
        tw * 0.5f, 0.0f,      tileW2, 0.0f,
        tw,        th * 0.5f, tileW,  tileH2,
        tw * 0.5f, th,        tileW2, tileH,
    };
    const unsigned int tileIndices[] = {0, 1, 3, 3, 1, 2}; // dois triângulos formam o losango

    GLuint tileVAO = 0;
    GLuint tileVBO = 0;
    GLuint tileEBO = 0;
    glGenVertexArrays(1, &tileVAO);
    glGenBuffers(1, &tileVBO);
    glGenBuffers(1, &tileEBO);

    glBindVertexArray(tileVAO);
    glBindBuffer(GL_ARRAY_BUFFER, tileVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(tileVertices), tileVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tileEBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(tileIndices), tileIndices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);

    // geometria do personagem: um retangulo "em pé" centrado na base (y=0)
    // a UV cobre apenas 1 quadro do spritesheet (1/PLAYER_FRAMES de largura)
    const float pHalfW = tw * 0.32f;
    const float pHeight = tw * 0.80f;
    const float uCell = 1.0f / static_cast<float>(PLAYER_FRAMES);
    const float playerVertices[] = {
        // x,        y,        u,      v
        -pHalfW, pHeight,  0.0f,   0.0f,  // topo esquerdo
         pHalfW, pHeight,  uCell,  0.0f,  // topo direito
        -pHalfW, 0.0f,     0.0f,   1.0f,  // base esquerda
         pHalfW, pHeight,  uCell,  0.0f,  // topo direito
         pHalfW, 0.0f,     uCell,  1.0f,  // base direita
        -pHalfW, 0.0f,     0.0f,   1.0f,  // base esquerda
    };

    GLuint playerVAO = 0;
    GLuint playerVBO = 0;
    glGenVertexArrays(1, &playerVAO);
    glGenBuffers(1, &playerVBO);
    glBindVertexArray(playerVAO);
    glBindBuffer(GL_ARRAY_BUFFER, playerVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(playerVertices), playerVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);

    // geometria do cubinho isometrico com 7 pontos
    // topo e um losango, e as faces laterais descem pra dar volume
    const float hs = tw * 0.25f; // meia largura
    const float vs = hs * 0.5f;  // meia altura do topo
    const float ch = vs;          // altura das faces laterais
    const float cubeVertices[] = {
         0.0f,        vs,   // 0: ponta de cima
         hs,        0.0f,   // 1: ponta direita
         0.0f,       -vs,   // 2: ponta de baixo
        -hs,        0.0f,   // 3: ponta esquerda
         0.0f, -vs - ch,   // 4: base central
        -hs,        -ch,   // 5: base esquerda
         hs,        -ch,   // 6: base direita
    };
    // cada par de triangulos forma uma face
    const unsigned int cubeIndices[] = {
        0, 1, 2,  0, 2, 3,   // topo
        3, 2, 4,  3, 4, 5,   // face esquerda
        1, 2, 4,  1, 4, 6,   // face direita
    };

    GLuint markerVAO = 0;
    GLuint markerVBO = 0;
    GLuint markerEBO = 0;
    glGenVertexArrays(1, &markerVAO);
    glGenBuffers(1, &markerVBO);
    glGenBuffers(1, &markerEBO);

    glBindVertexArray(markerVAO);
    glBindBuffer(GL_ARRAY_BUFFER, markerVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(cubeVertices), cubeVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, markerEBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(cubeIndices), cubeIndices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);

    // shaders do texto: posiciona cada pixel da letra usando matriz ortográfica
    const char *textVertexShader =
        "#version 330 core\n"
        "layout (location = 0) in vec3 vp;\n"
        "uniform mat4 proj;\n"
        "uniform mat4 model;\n"
        "void main() {\n"
        "  gl_Position = proj * model * vec4(vp, 1.0);\n"
        "}\n";

    const char *textFragmentShader =
        "#version 330 core\n"
        "uniform vec4 cor;\n"
        "out vec4 FragColor;\n"
        "void main() {\n"
        "  FragColor = cor;\n"
        "}\n";

    GLuint textProgram = createProgram(textVertexShader, textFragmentShader);

    const float quadVertices[] = {
        0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        1.0f, 0.0f, 0.0f,
        1.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
    };

    GLuint textVAO = 0;
    GLuint textVBO = 0;
    glGenVertexArrays(1, &textVAO);
    glGenBuffers(1, &textVBO);
    glBindVertexArray(textVAO);
    glBindBuffer(GL_ARRAY_BUFFER, textVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quadVertices), quadVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);

    // projecao que faz 0,0 ser canto superior esquerdo da tela em pixels
    glm::mat4 textProj = glm::ortho(0.0f, (float)g_gl_width, (float)g_gl_height, 0.0f, -1.0f, 1.0f);

    float tempoAnterior = static_cast<float>(glfwGetTime());
    KeyLatch keyLatch;

    while (!glfwWindowShouldClose(g_window)) {
        glfwPollEvents();
        if (glfwGetKey(g_window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(g_window, 1);
        }

        // se o jogo acabou e o jogador apertar enter, recomeça
        const bool enterNow = glfwGetKey(g_window, GLFW_KEY_ENTER) == GLFW_PRESS;
        if (enterNow && !keyLatch.enter && g_state != GAME_RUNNING) {
            resetGame(tempoAnterior);
        }
        keyLatch.enter = enterNow;

        if (g_state == GAME_RUNNING) {
            // 4 direções retas (setas) + 4 diagonais (Q E Z C) = 8 direções isométricas
            processMovementKey(GLFW_KEY_UP,    keyLatch.up,    DIRECTION_SOUTH);
            processMovementKey(GLFW_KEY_DOWN,  keyLatch.down,  DIRECTION_NORTH);
            processMovementKey(GLFW_KEY_LEFT,  keyLatch.left,  DIRECTION_WEST);
            processMovementKey(GLFW_KEY_RIGHT, keyLatch.right, DIRECTION_EAST);
            processMovementKey(GLFW_KEY_Q,     keyLatch.q,     DIRECTION_SOUTHWEST);
            processMovementKey(GLFW_KEY_E,     keyLatch.e,     DIRECTION_SOUTHEAST);
            processMovementKey(GLFW_KEY_Z,     keyLatch.z,     DIRECTION_NORTHWEST);
            processMovementKey(GLFW_KEY_C,     keyLatch.c,     DIRECTION_NORTHEAST);
        }

        // move os inimigos uma casa a cada meio segundo
        const float tempoAtual = static_cast<float>(glfwGetTime());
        if (g_state == GAME_RUNNING && tempoAtual - tempoAnterior > 0.5f) {
            tempoAnterior = tempoAtual;
            for (int i = 0; i < g_numEnemies; i++) {
                if (g_enemies[i].axis == 0) {
                    g_enemies[i].c += g_enemies[i].dir;
                    // bate na borda e volta
                    if (g_enemies[i].c >= tmap->getWidth() - 1 || g_enemies[i].c <= 0)
                        g_enemies[i].dir *= -1;
                } else {
                    g_enemies[i].r += g_enemies[i].dir;
                    if (g_enemies[i].r >= tmap->getHeight() - 1 || g_enemies[i].r <= 0)
                        g_enemies[i].dir *= -1;
                }
            }
        }

        // checa se algum inimigo encostou no jogador
        if (g_state == GAME_RUNNING) {
            for (int i = 0; i < g_numEnemies; i++) {
                if (g_playerC == g_enemies[i].c && g_playerR == g_enemies[i].r) {
                    g_state = GAME_LOST;
                    break;
                }
            }
        }

        // limpa a tela com a cor de fundo
        glViewport(0, 0, g_gl_width, g_gl_height);
        glClearColor(0.12f, 0.18f, 0.20f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // desenha o mapa tile por tile
        glUseProgram(tileProgram);
        glBindVertexArray(tileVAO);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tmap->getTileSet());
        glUniform1i(glGetUniformLocation(tileProgram, "sprite"), 0);

        for (int r = 0; r < tmap->getHeight(); ++r) {
            for (int c = 0; c < tmap->getWidth(); ++c) {
                const int tileId = tmap->getTile(c, r);
                const int u = tileId % g_tilesetCols;
                const int v = tileId / g_tilesetCols;
                float tileX = 0.0f;
                float tileY = 0.0f;
                tview.computeDrawPosition(c, r, tw, th, tileX, tileY);

                glUniform1f(glGetUniformLocation(tileProgram, "offsetx"), u * tileW);
                glUniform1f(glGetUniformLocation(tileProgram, "offsety"), v * tileH);
                glUniform1f(glGetUniformLocation(tileProgram, "tx"), tileX);
                glUniform1f(glGetUniformLocation(tileProgram, "ty"), tileY);
                glUniform1f(glGetUniformLocation(tileProgram, "layer_z"), tmap->getZ());
                glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, 0);
            }
        }

        // desliga o depth test pra os objetos sempre aparecerem em cima do mapa
        glDisable(GL_DEPTH_TEST);

        // lava (laranja), moedas ainda nao coletadas (dourado) e inimigos (vermelho)
        for (int i = 0; i < g_numLava; i++) {
            drawMarker(markerProgram, markerVAO, g_lava[i].c, g_lava[i].r, 1.0f, 0.45f, 0.05f);
        }
        for (int i = 0; i < g_numCoins; i++) {
            if (!g_coins[i].taken) {
                drawMarker(markerProgram, markerVAO, g_coins[i].c, g_coins[i].r, 1.0f, 0.85f, 0.1f);
            }
        }
        for (int i = 0; i < g_numEnemies; i++) {
            drawMarker(markerProgram, markerVAO, g_enemies[i].c, g_enemies[i].r, 1.0f, 0.0f, 0.0f);
        }

        // desenha o personagem como sprite animado (troca de quadro com o tempo)
        glUseProgram(tileProgram);
        glBindVertexArray(playerVAO);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, playerTexture);
        glUniform1i(glGetUniformLocation(tileProgram, "sprite"), 0);
        {
            float px = 0.0f;
            float py = 0.0f;
            tview.computeDrawPosition(g_playerC, g_playerR, tw, th, px, py);
            const int frame = ((int)(glfwGetTime() / 0.18)) % PLAYER_FRAMES;
            glUniform1f(glGetUniformLocation(tileProgram, "offsetx"), frame * uCell);
            glUniform1f(glGetUniformLocation(tileProgram, "offsety"), 0.0f);
            glUniform1f(glGetUniformLocation(tileProgram, "tx"), px + tw * 0.5f);
            glUniform1f(glGetUniformLocation(tileProgram, "ty"), py + th * 0.5f);
            glUniform1f(glGetUniformLocation(tileProgram, "layer_z"), 0.05f);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }

        // desenha o texto (HUD) na tela por cima de tudo
        glUseProgram(textProgram);
        glUniformMatrix4fv(glGetUniformLocation(textProgram, "proj"), 1, GL_FALSE, glm::value_ptr(textProj));
        const float escala = 3.0f;
        char placar[64];
        snprintf(placar, sizeof(placar), "MOEDAS %d/%d", g_coinsCollected, g_numCoins);
        drawText(textProgram, textVAO, 10.0f, 10.0f, placar, 1.0f, 0.85f, 0.1f, escala);
        drawText(textProgram, textVAO, 10.0f, 40.0f, "SETAS E QEZC MOVER", 1.0f, 1.0f, 1.0f, 2.0f);
        if (g_state == GAME_WON) {
            drawText(textProgram, textVAO, 10.0f, 150.0f, "VOCE VENCEU", 0.0f, 1.0f, 0.0f, escala * 2.0f);
            drawText(textProgram, textVAO, 10.0f, 210.0f, "ENTER JOGAR DE NOVO", 1.0f, 1.0f, 0.0f, escala);
        } else if (g_state == GAME_LOST) {
            drawText(textProgram, textVAO, 10.0f, 150.0f, "VOCE PERDEU", 1.0f, 0.3f, 0.0f, escala * 2.0f);
            drawText(textProgram, textVAO, 10.0f, 210.0f, "ENTER JOGAR DE NOVO", 1.0f, 1.0f, 0.0f, escala);
        }
        glEnable(GL_DEPTH_TEST);

        glfwSwapBuffers(g_window);
    }

    glDeleteVertexArrays(1, &tileVAO);
    glDeleteBuffers(1, &tileVBO);
    glDeleteBuffers(1, &tileEBO);
    glDeleteVertexArrays(1, &playerVAO);
    glDeleteBuffers(1, &playerVBO);
    glDeleteVertexArrays(1, &markerVAO);
    glDeleteBuffers(1, &markerVBO);
    glDeleteBuffers(1, &markerEBO);
    glDeleteVertexArrays(1, &textVAO);
    glDeleteBuffers(1, &textVBO);
    glDeleteProgram(tileProgram);
    glDeleteProgram(markerProgram);
    glDeleteProgram(textProgram);
    glDeleteTextures(1, &tilesetTexture);
    glDeleteTextures(1, &playerTexture);
    delete[] g_originalMap;
    delete tmap;
    glfwDestroyWindow(g_window);
    glfwTerminate();
    return 0;
}
