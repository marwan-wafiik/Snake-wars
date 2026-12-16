#include <windows.h>
#include <mmsystem.h>
#include <gl/gl.h>
#include <gl/glut.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>

// Link OpenGL, GLUT, and Windows Multimedia libraries automatically in Visual Studio
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "glu32.lib")
#pragma comment(lib, "glut32.lib")
#pragma comment(lib, "winmm.lib")

#define GRID_SIZE 30
#define MAX_LEN 900
#define WIN_ROUNDS 5
#define PI 3.14159265f
#define MAX_PARTICLES 20

// Game States
enum GameState { STATE_MENU, STATE_PLAYING, STATE_PAUSED, STATE_ROUND_OVER, STATE_GAME_OVER };
GameState gameState = STATE_MENU;

int gameMode = 2;    // 1 = 1-Player (vs AI), 2 = 2-Player
int selectedMap = 0; // 0 = Open, 1 = Pillars, 2 = Corridors
int bestScore = 0;

int obstacles[GRID_SIZE][GRID_SIZE];

struct Snake {
    int x[MAX_LEN];
    int y[MAX_LEN];
    int length;
    int dir;          // 0:Right, 1:Up, 2:Left, 3:Down
    int dirQueue[2];  // Input buffer for 2 quick key presses
    int queueCount;
    int score;
    int roundsWon;
    int applesEaten;
    int powerUpsUsed;
    int totalApples;
    int totalPowerUps;
    int maxLength;
    int speedTimer;
    int shieldActive;
    int reverseTimer;
    bool alive;
};

Snake p1, p2;

int appleX[2], appleY[2];
int starX = -1, starY = -1, starActive = 0, starTimer = 0;
float starAngle = 0.0f;

int pUpX = -1, pUpY = -1, pUpType = 0, pUpActive = 0, pUpSpawnTimer = 0;
int roundNumber = 1;
char roundMessage[128] = "";

// In-Game Juice: 15-particle burst + 3-frame screen-shake
struct Particle {
    float x, y, vx, vy;
    float r, g, b;
    int life;
};
Particle particles[MAX_PARTICLES];
int shakeFrames = 0;

// --- Voice-Over & Overlapping Sound Helpers ---
// Plays announcer voice-over WAV asynchronously (never freezes game loop)
void PlayVoiceOver(const char* wavFile) {
    PlaySoundA(wavFile, NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT);
}

// Plays overlapping SFX/BGM via MCI so it does not cut off PlaySound voice-overs
void PlayOverlapSFX(const char* alias, const char* file) {
    char cmd[256];
    sprintf(cmd, "close %s", alias);
    mciSendStringA(cmd, NULL, 0, NULL);
    sprintf(cmd, "open \"%s\" alias %s", file, alias);
    if (mciSendStringA(cmd, NULL, 0, NULL) == 0) {
        sprintf(cmd, "play %s from 0", alias);
        mciSendStringA(cmd, NULL, 0, NULL);
    }
}

void SpawnParticles(float cx, float cy, float r, float g, float b) {
    for (int i = 0; i < 15; i++) {
        float ang = (2.0f * PI * i) / 15.0f + ((rand() % 20) * 0.01f);
        float spd = 0.12f + (rand() % 15) * 0.015f;
        particles[i].x = cx;
        particles[i].y = cy;
        particles[i].vx = cosf(ang) * spd;
        particles[i].vy = sinf(ang) * spd;
        particles[i].r = r;
        particles[i].g = g;
        particles[i].b = b;
        particles[i].life = 10;
    }
}

void DrawText(float x, float y, const char* text, void* font = GLUT_BITMAP_HELVETICA_18) {
    glRasterPos2f(x, y);
    for (int i = 0; text[i] != '\0'; i++) {
        glutBitmapCharacter(font, text[i]);
    }
}

void DrawCircle(float cx, float cy, float r, int segments = 16) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int i = 0; i <= segments; i++) {
        float angle = 2.0f * PI * i / segments;
        glVertex2f(cx + r * cosf(angle), cy + r * sinf(angle));
    }
    glEnd();
}

void DrawArc(float cx, float cy, float r, float startDeg, float endDeg) {
    glBegin(GL_LINE_STRIP);
    for (int i = 0; i <= 16; i++) {
        float deg = startDeg + (endDeg - startDeg) * i / 16.0f;
        float rad = deg * PI / 180.0f;
        glVertex2f(cx + r * cosf(rad), cy + r * sinf(rad));
    }
    glEnd();
}

void BuildMap(int mapId) {
    for (int x = 0; x < GRID_SIZE; x++)
        for (int y = 0; y < GRID_SIZE; y++)
            obstacles[x][y] = 0;

    if (mapId == 1) {
        for (int i = 7; i <= 9; i++) {
            for (int j = 7; j <= 9; j++) {
                obstacles[i][j] = 1;
                obstacles[GRID_SIZE - 1 - i][j] = 1;
                obstacles[i][GRID_SIZE - 1 - j] = 1;
                obstacles[GRID_SIZE - 1 - i][GRID_SIZE - 1 - j] = 1;
            }
        }
    } else if (mapId == 2) {
        for (int x = 10; x < 20; x++) {
            if (x != 14 && x != 15) {
                obstacles[x][10] = 1;
                obstacles[x][19] = 1;
            }
        }
    }
}

bool IsCellFree(int cx, int cy) {
    if (cx < 0 || cx >= GRID_SIZE || cy < 0 || cy >= GRID_SIZE) return false;
    if (obstacles[cx][cy] != 0) return false;
    for (int i = 0; i < p1.length; i++) if (p1.x[i] == cx && p1.y[i] == cy) return false;
    for (int i = 0; i < p2.length; i++) if (p2.x[i] == cx && p2.y[i] == cy) return false;
    for (int i = 0; i < 2; i++) if (appleX[i] == cx && appleY[i] == cy) return false;
    if (starActive && starX == cx && starY == cy) return false;
    if (pUpActive && pUpX == cx && pUpY == cy) return false;
    return true;
}

void SpawnFreeCell(int &outX, int &outY) {
    int fx[MAX_LEN], fy[MAX_LEN], count = 0;
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int y = 0; y < GRID_SIZE; y++) {
            if (IsCellFree(x, y)) { fx[count] = x; fy[count] = y; count++; }
        }
    }
    if (count > 0) {
        int pick = rand() % count;
        outX = fx[pick];
        outY = fy[pick];
    } else {
        outX = -1; outY = -1;
    }
}

void InitRound() {
    BuildMap(selectedMap);

    p1.length = 4;
    for (int i = 0; i < p1.length; i++) { p1.x[i] = 6 - i; p1.y[i] = 4; }
    p1.dir = 0; p1.queueCount = 0; p1.applesEaten = 0; p1.powerUpsUsed = 0;
    p1.speedTimer = 0; p1.shieldActive = 0; p1.reverseTimer = 0; p1.alive = true;

    p2.length = 4;
    for (int i = 0; i < p2.length; i++) { p2.x[i] = 23 + i; p2.y[i] = 25; }
    p2.dir = 2; p2.queueCount = 0; p2.applesEaten = 0; p2.powerUpsUsed = 0;
    p2.speedTimer = 0; p2.shieldActive = 0; p2.reverseTimer = 0; p2.alive = true;

    appleX[0] = appleY[0] = -1;
    appleX[1] = appleY[1] = -1;
    starActive = 0; starTimer = 60;
    pUpActive = 0; pUpSpawnTimer = 45;
    shakeFrames = 0;
    for (int i = 0; i < MAX_PARTICLES; i++) particles[i].life = 0;

    SpawnFreeCell(appleX[0], appleY[0]);
    SpawnFreeCell(appleX[1], appleY[1]);
    PlayVoiceOver("vo_round_start.wav");
    PlayOverlapSFX("bgm", "bgm.mp3");
}

void StartNewMatch() {
    p1.score = 0; p1.roundsWon = 0; p1.totalApples = 0; p1.totalPowerUps = 0; p1.maxLength = 4;
    p2.score = 0; p2.roundsWon = 0; p2.totalApples = 0; p2.totalPowerUps = 0; p2.maxLength = 4;
    roundNumber = 1;
    InitRound();
    gameState = STATE_PLAYING;
}

void UpdateWindowTitle() {
    char title[160];
    sprintf(title, "Snake Wars 2D | P1(Green): %d (R:%d) | P2(Blue): %d (R:%d) | Best: %d",
            p1.score, p1.roundsWon, p2.score, p2.roundsWon, bestScore);
    glutSetWindowTitle(title);
}

void EnqueueDir(Snake &s, int newDir) {
    if (s.reverseTimer > 0) newDir = (newDir + 2) % 4;
    int lastPlanned = (s.queueCount > 0) ? s.dirQueue[s.queueCount - 1] : s.dir;
    if (newDir == lastPlanned || (newDir + 2) % 4 == lastPlanned) return;
    if (s.queueCount < 2) s.dirQueue[s.queueCount++] = newDir;
}

bool WillCollide(int nx, int ny) {
    if (nx < 0 || nx >= GRID_SIZE || ny < 0 || ny >= GRID_SIZE) return true;
    if (obstacles[nx][ny] == 1) return true;
    for (int i = 0; i < p1.length; i++) if (p1.x[i] == nx && p1.y[i] == ny) return true;
    for (int i = 0; i < p2.length; i++) if (p2.x[i] == nx && p2.y[i] == ny) return true;
    return false;
}

// BFS Flood-Fill: counts reachable free cells (capped at 120) so AI avoids dead-end traps
int CountReachableCells(int sx, int sy) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qy[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    vis[sx][sy] = true;
    qx[tail] = sx; qy[tail] = sy; tail++;
    while (head < tail && tail < 120) {
        int cx = qx[head], cy = qy[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (nx >= 0 && nx < GRID_SIZE && ny >= 0 && ny < GRID_SIZE && !vis[nx][ny] && !WillCollide(nx, ny)) {
                vis[nx][ny] = true;
                qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    return tail;
}

// Upgraded AI: combines Manhattan distance with BFS flood-fill dead-end avoidance
void ComputeAIMove() {
    int dx[4] = { 1, 0, -1, 0 };
    int dy[4] = { 0, 1, 0, -1 };

    int targetX = appleX[0], targetY = appleY[0];
    int d0 = abs(p2.x[0] - appleX[0]) + abs(p2.y[0] - appleY[0]);
    int d1 = abs(p2.x[0] - appleX[1]) + abs(p2.y[0] - appleY[1]);
    if (d1 < d0) { targetX = appleX[1]; targetY = appleY[1]; }
    if (starActive) {
        int ds = abs(p2.x[0] - starX) + abs(p2.y[0] - starY);
        if (ds < d0 && ds < d1) { targetX = starX; targetY = starY; }
    }

    int bestDir = p2.dir, bestRank = 999999;
    for (int d = 0; d < 4; d++) {
        if ((d + 2) % 4 == p2.dir) continue;
        int nx = p2.x[0] + dx[d], ny = p2.y[0] + dy[d];
        if (!WillCollide(nx, ny)) {
            int space = CountReachableCells(nx, ny);
            int dist = abs(nx - targetX) + abs(ny - targetY);
            // Penalize tight dead-ends heavily so AI survives longer
            int penalty = (space < p2.length + 4) ? (200 - space) * 10 : 0;
            int rank = dist + penalty;
            if (rank < bestRank) { bestRank = rank; bestDir = d; }
        }
    }
    p2.dir = bestDir;
}

void StepSnake(Snake &s, Snake &opponent) {
    if (!s.alive) return;
    if (s.queueCount > 0) {
        s.dir = s.dirQueue[0];
        s.dirQueue[0] = s.dirQueue[1];
        s.queueCount--;
    }

    int dx[4] = { 1, 0, -1, 0 };
    int dy[4] = { 0, 1, 0, -1 };
    int nx = s.x[0] + dx[s.dir];
    int ny = s.y[0] + dy[s.dir];

    if (WillCollide(nx, ny)) {
        if (s.shieldActive) {
            s.shieldActive = 0;
            shakeFrames = 3;
            bool escaped = false;
            for (int d = 0; d < 4; d++) {
                if ((d + 2) % 4 == s.dir) continue;
                int tx = s.x[0] + dx[d], ty = s.y[0] + dy[d];
                if (!WillCollide(tx, ty)) { s.dir = d; nx = tx; ny = ty; escaped = true; break; }
            }
            if (!escaped) { s.alive = false; shakeFrames = 3; return; }
        } else {
            s.alive = false; shakeFrames = 3; return;
        }
    }

    for (int i = s.length; i > 0; i--) { s.x[i] = s.x[i - 1]; s.y[i] = s.y[i - 1]; }
    s.x[0] = nx; s.y[0] = ny;

    for (int i = 0; i < 2; i++) {
        if (nx == appleX[i] && ny == appleY[i]) {
            if (s.length < MAX_LEN - 1) s.length++;
            s.score += 1; s.applesEaten++; s.totalApples++;
            if (s.length > s.maxLength) s.maxLength = s.length;
            if (s.score > bestScore) bestScore = s.score;
            SpawnParticles(nx + 0.5f, ny + 0.5f, 1.0f, 0.25f, 0.25f);
            PlayOverlapSFX("eat", "eat.wav");
            SpawnFreeCell(appleX[i], appleY[i]);
        }
    }

    if (starActive && nx == starX && ny == starY) {
        int grow = 3;
        while (grow-- > 0 && s.length < MAX_LEN - 1) {
            s.x[s.length] = s.x[s.length - 1]; s.y[s.length] = s.y[s.length - 1]; s.length++;
        }
        s.score += 3;
        if (s.length > s.maxLength) s.maxLength = s.length;
        if (s.score > bestScore) bestScore = s.score;
        SpawnParticles(nx + 0.5f, ny + 0.5f, 1.0f, 0.85f, 0.1f);
        PlayVoiceOver("vo_star.wav");
        starActive = 0; starTimer = 80;
    }

    if (pUpActive && nx == pUpX && ny == pUpY) {
        s.powerUpsUsed++; s.totalPowerUps++;
        SpawnParticles(nx + 0.5f, ny + 0.5f, 0.2f, 0.9f, 1.0f);
        if (pUpType == 0) { s.speedTimer = 45; PlayVoiceOver("vo_speed.wav"); }
        else if (pUpType == 1) { s.shieldActive = 1; PlayVoiceOver("vo_shield.wav"); }
        else if (pUpType == 2) { opponent.reverseTimer = 40; PlayVoiceOver("vo_reverse.wav"); }
        pUpActive = 0; pUpSpawnTimer = 60;
    }
}

void DrawSnake(Snake &s, float r, float g, float b) {
    for (int i = 1; i < s.length; i++) {
        float shade = 1.0f - 0.35f * ((float)i / (s.length + 1));
        glColor3f(r * shade, g * shade, b * shade);
        glBegin(GL_QUADS);
        glVertex2f(s.x[i] + 0.08f, s.y[i] + 0.08f);
        glVertex2f(s.x[i] + 0.92f, s.y[i] + 0.08f);
        glVertex2f(s.x[i] + 0.92f, s.y[i] + 0.92f);
        glVertex2f(s.x[i] + 0.08f, s.y[i] + 0.92f);
        glEnd();
    }

    glColor3f(r, g, b);
    glBegin(GL_QUADS);
    glVertex2f(s.x[0] + 0.04f, s.y[0] + 0.04f);
    glVertex2f(s.x[0] + 0.96f, s.y[0] + 0.04f);
    glVertex2f(s.x[0] + 0.96f, s.y[0] + 0.96f);
    glVertex2f(s.x[0] + 0.04f, s.y[0] + 0.96f);
    glEnd();

    if (s.shieldActive) {
        glColor3f(1.0f, 1.0f, 1.0f);
        glLineWidth(2.0f);
        glBegin(GL_LINE_LOOP);
        glVertex2f(s.x[0] - 0.05f, s.y[0] - 0.05f);
        glVertex2f(s.x[0] + 1.05f, s.y[0] - 0.05f);
        glVertex2f(s.x[0] + 1.05f, s.y[0] + 1.05f);
        glVertex2f(s.x[0] - 0.05f, s.y[0] + 1.05f);
        glEnd();
        glLineWidth(1.0f);
    }

    float cx = s.x[0] + 0.5f, cy = s.y[0] + 0.5f;
    if (s.alive) {
        float dx[4] = { 0.22f, 0.0f, -0.22f, 0.0f };
        float dy[4] = { 0.0f, 0.22f, 0.0f, -0.22f };
        glColor3f(1.0f, 1.0f, 1.0f);
        DrawCircle(cx + dx[s.dir], cy + dy[s.dir], 0.16f);
        glColor3f(0.0f, 0.0f, 0.0f);
        DrawCircle(cx + dx[s.dir] * 1.25f, cy + dy[s.dir] * 1.25f, 0.08f);
    } else {
        glColor3f(1.0f, 1.0f, 1.0f);
        DrawCircle(cx - 0.18f, cy + 0.18f, 0.08f);
        DrawCircle(cx + 0.18f, cy + 0.18f, 0.08f);
        glColor3f(1.0f, 0.2f, 0.2f);
        glLineWidth(2.0f);
        DrawArc(cx, cy - 0.25f, 0.22f, 20.0f, 160.0f);
        glLineWidth(1.0f);
    }
}

void OnDisplay() {
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // 3-frame collision screen-shake
    if (shakeFrames > 0) {
        float sx = ((rand() % 11) - 5) * 0.08f;
        float sy = ((rand() % 11) - 5) * 0.08f;
        glTranslatef(sx, sy, 0.0f);
    }

    glColor3f(0.14f, 0.16f, 0.25f);
    glBegin(GL_LINES);
    for (int i = 0; i <= GRID_SIZE; i++) {
        glVertex2f((float)i, 0.0f); glVertex2f((float)i, (float)GRID_SIZE);
        glVertex2f(0.0f, (float)i); glVertex2f((float)GRID_SIZE, (float)i);
    }
    glEnd();

    glColor3f(0.45f, 0.48f, 0.58f);
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int y = 0; y < GRID_SIZE; y++) {
            if (obstacles[x][y]) {
                glBegin(GL_QUADS);
                glVertex2f(x + 0.05f, y + 0.05f); glVertex2f(x + 0.95f, y + 0.05f);
                glVertex2f(x + 0.95f, y + 0.95f); glVertex2f(x + 0.05f, y + 0.95f);
                glEnd();
            }
        }
    }

    glColor3f(0.95f, 0.22f, 0.22f);
    for (int i = 0; i < 2; i++) if (appleX[i] >= 0) DrawCircle(appleX[i] + 0.5f, appleY[i] + 0.5f, 0.36f);

    if (starActive) {
        glPushMatrix();
        glTranslatef(starX + 0.5f, starY + 0.5f, 0.0f);
        glRotatef(starAngle, 0.0f, 0.0f, 1.0f);
        glColor3f(1.0f, 0.85f, 0.1f);
        glBegin(GL_TRIANGLES);
        glVertex2f(0.0f, 0.45f); glVertex2f(-0.38f, -0.25f); glVertex2f(0.38f, -0.25f);
        glVertex2f(0.0f, -0.45f); glVertex2f(-0.38f, 0.25f); glVertex2f(0.38f, 0.25f);
        glEnd();
        glPopMatrix();
    }

    if (pUpActive) {
        if (pUpType == 0) glColor3f(0.1f, 0.9f, 1.0f);
        else if (pUpType == 1) glColor3f(0.95f, 0.95f, 1.0f);
        else glColor3f(0.85f, 0.3f, 0.95f);

        glBegin(GL_POLYGON);
        glVertex2f(pUpX + 0.5f, pUpY + 0.92f); glVertex2f(pUpX + 0.92f, pUpY + 0.5f);
        glVertex2f(pUpX + 0.5f, pUpY + 0.08f); glVertex2f(pUpX + 0.08f, pUpY + 0.5f);
        glEnd();
    }

    DrawSnake(p1, 0.2f, 0.88f, 0.35f);
    DrawSnake(p2, 0.25f, 0.55f, 0.98f);

    // 15-particle GL_POINTS burst
    glPointSize(5.0f);
    glBegin(GL_POINTS);
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (particles[i].life > 0) {
            glColor3f(particles[i].r, particles[i].g, particles[i].b);
            glVertex2f(particles[i].x, particles[i].y);
        }
    }
    glEnd();
    glPointSize(1.0f);

    // Top HUD Bar
    glLoadIdentity();
    glColor3f(0.08f, 0.1f, 0.18f);
    glBegin(GL_QUADS);
    glVertex2f(0.0f, 30.0f); glVertex2f(30.0f, 30.0f);
    glVertex2f(30.0f, 33.0f); glVertex2f(0.0f, 33.0f);
    glEnd();

    char hud[128];
    glColor3f(0.3f, 0.95f, 0.4f);
    sprintf(hud, "P1: %d  Rounds:%d/5 %s%s%s", p1.score, p1.roundsWon,
            p1.shieldActive ? "[SHIELD]" : "", p1.speedTimer > 0 ? "[FAST]" : "", p1.reverseTimer > 0 ? "[REV]" : "");
    DrawText(0.5f, 31.2f, hud, GLUT_BITMAP_HELVETICA_12);

    glColor3f(0.4f, 0.7f, 1.0f);
    sprintf(hud, "P2(%s): %d  Rounds:%d/5 %s%s%s", gameMode == 1 ? "AI" : "WASD",
            p2.score, p2.roundsWon,
            p2.shieldActive ? "[SHIELD]" : "", p2.speedTimer > 0 ? "[FAST]" : "", p2.reverseTimer > 0 ? "[REV]" : "");
    DrawText(15.5f, 31.2f, hud, GLUT_BITMAP_HELVETICA_12);

    if (gameState != STATE_PLAYING) {
        glColor4f(0.05f, 0.06f, 0.12f, 0.86f);
        glBegin(GL_QUADS);
        glVertex2f(3.0f, 5.0f); glVertex2f(27.0f, 5.0f);
        glVertex2f(27.0f, 25.0f); glVertex2f(3.0f, 25.0f);
        glEnd();

        char line[128];
        if (gameState == STATE_MENU) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(10.2f, 22.0f, "SNAKE WARS (2D)", GLUT_BITMAP_HELVETICA_18);
            glColor3f(1.0f, 1.0f, 1.0f);
            sprintf(line, "Mode [1/2]: %s", gameMode == 1 ? "1-Player (vs BFS AI)" : "2-Player (Arrows vs WASD)");
            DrawText(5.5f, 18.0f, line);
            const char* mapNames[3] = { "Map 1: Open Arena", "Map 2: Four Pillars", "Map 3: Twin Gates" };
            sprintf(line, "Map [M]: %s", mapNames[selectedMap]);
            DrawText(5.5f, 15.5f, line);
            glColor3f(0.3f, 0.95f, 0.4f);
            DrawText(7.5f, 11.5f, "Press ENTER or SPACE to Start");
            glColor3f(0.8f, 0.8f, 0.8f);
            DrawText(5.5f, 8.0f, "Controls: P=Pause | R=Restart | ESC=Exit", GLUT_BITMAP_HELVETICA_12);
        } else if (gameState == STATE_PAUSED) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(12.2f, 17.0f, "PAUSED");
            glColor3f(1.0f, 1.0f, 1.0f);
            DrawText(8.5f, 14.0f, "Press P to Resume or R to Restart");
        } else if (gameState == STATE_ROUND_OVER) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(7.5f, 21.5f, roundMessage);
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> Len:%d  Apples:%d  PowerUps:%d", p1.length, p1.applesEaten, p1.powerUpsUsed);
            DrawText(5.0f, 17.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> Len:%d  Apples:%d  PowerUps:%d", p2.length, p2.applesEaten, p2.powerUpsUsed);
            DrawText(5.0f, 14.5f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(1.0f, 1.0f, 1.0f);
            DrawText(7.8f, 10.0f, "Press SPACE for Next Round");
        } else if (gameState == STATE_GAME_OVER) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(7.5f, 22.0f, p1.roundsWon >= WIN_ROUNDS ? "PLAYER 1 WINS THE MATCH!" : "PLAYER 2 WINS THE MATCH!");
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> MaxLen:%d  Apples:%d  PowerUps:%d  Score:%d", p1.maxLength, p1.totalApples, p1.totalPowerUps, p1.score);
            DrawText(3.8f, 18.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> MaxLen:%d  Apples:%d  PowerUps:%d  Score:%d", p2.maxLength, p2.totalApples, p2.totalPowerUps, p2.score);
            DrawText(3.8f, 15.2f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(1.0f, 1.0f, 1.0f);
            sprintf(line, "Best Score: %d", bestScore);
            DrawText(10.5f, 11.8f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f);
            DrawText(7.2f, 8.2f, "Press R for Rematch or M for Menu");
        }
    }

    glutSwapBuffers();
}

void OnTimer(int value) {
    starAngle += 8.0f;
    if (starAngle >= 360.0f) starAngle -= 360.0f;

    if (shakeFrames > 0) shakeFrames--;
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (particles[i].life > 0) {
            particles[i].x += particles[i].vx;
            particles[i].y += particles[i].vy;
            particles[i].life--;
        }
    }

    int delay = 210;
    if (gameState == STATE_PLAYING) {
        if (p1.speedTimer > 0) p1.speedTimer--;
        if (p2.speedTimer > 0) p2.speedTimer--;
        if (p1.reverseTimer > 0) p1.reverseTimer--;
        if (p2.reverseTimer > 0) p2.reverseTimer--;

        if (!starActive) {
            if (--starTimer <= 0) { SpawnFreeCell(starX, starY); starActive = 1; starTimer = 70; }
        } else if (--starTimer <= 0) { starActive = 0; starTimer = 80; }

        if (!pUpActive && --pUpSpawnTimer <= 0) {
            SpawnFreeCell(pUpX, pUpY); pUpType = rand() % 3; pUpActive = 1;
        }

        if (gameMode == 1) ComputeAIMove();
        StepSnake(p1, p2);
        StepSnake(p2, p1);

        if (p1.alive && p2.alive && p1.x[0] == p2.x[0] && p1.y[0] == p2.y[0]) {
            p1.alive = false; p2.alive = false; shakeFrames = 3;
        }

        if (!p1.alive || !p2.alive) {
            if (!p1.alive && !p2.alive) sprintf(roundMessage, "Round %d: Head-on! Both Lose!", roundNumber);
            else if (!p1.alive) { p2.roundsWon++; sprintf(roundMessage, "Round %d: Player 2 Wins Round!", roundNumber); }
            else { p1.roundsWon++; sprintf(roundMessage, "Round %d: Player 1 Wins Round!", roundNumber); }

            if (p1.roundsWon >= WIN_ROUNDS || p2.roundsWon >= WIN_ROUNDS) {
                gameState = STATE_GAME_OVER;
                PlayVoiceOver("vo_win.wav");
            } else {
                roundNumber++;
                gameState = STATE_ROUND_OVER;
            }
        }

        int maxLen = (p1.length > p2.length) ? p1.length : p2.length;
        delay = 226 - (maxLen * 4);
        if (delay < 70) delay = 70;
        if (p1.speedTimer > 0 || p2.speedTimer > 0) delay = (int)(delay * 0.65f);

        UpdateWindowTitle();
    }

    glutPostRedisplay();
    glutTimerFunc(delay, OnTimer, 0);
}

void OnKeyPress(unsigned char key, int x, int y) {
    if (key == 27) exit(0);
    if (gameState == STATE_MENU) {
        if (key == '1') gameMode = 1;
        else if (key == '2') gameMode = 2;
        else if (key == 'm' || key == 'M') selectedMap = (selectedMap + 1) % 3;
        else if (key == 13 || key == ' ') StartNewMatch();
    } else if (gameState == STATE_PLAYING) {
        if (gameMode == 2) {
            if (key == 'd' || key == 'D') EnqueueDir(p2, 0);
            else if (key == 'w' || key == 'W') EnqueueDir(p2, 1);
            else if (key == 'a' || key == 'A') EnqueueDir(p2, 2);
            else if (key == 's' || key == 'S') EnqueueDir(p2, 3);
        }
        if (key == 'p' || key == 'P') gameState = STATE_PAUSED;
        else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_PAUSED) {
        if (key == 'p' || key == 'P') gameState = STATE_PLAYING;
        else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_ROUND_OVER) {
        if (key == ' ' || key == 13) { InitRound(); gameState = STATE_PLAYING; }
    } else if (gameState == STATE_GAME_OVER) {
        if (key == 'r' || key == 'R') StartNewMatch();
        else if (key == 'm' || key == 'M') gameState = STATE_MENU;
    }
    glutPostRedisplay();
}

void OnSpecialKeyPress(int key, int x, int y) {
    if (gameState == STATE_PLAYING) {
        if (key == GLUT_KEY_RIGHT) EnqueueDir(p1, 0);
        else if (key == GLUT_KEY_UP) EnqueueDir(p1, 1);
        else if (key == GLUT_KEY_LEFT) EnqueueDir(p1, 2);
        else if (key == GLUT_KEY_DOWN) EnqueueDir(p1, 3);
    }
}

void SetTransformations() {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0.0, GRID_SIZE, 0.0, GRID_SIZE + 3.0);
}

void OnReshape(int w, int h) {
    if (h == 0) h = 1;
    glViewport(0, 0, w, h);
    SetTransformations();
}

void InitGraphics(int argc, char* argv[]) {
    srand((unsigned int)time(NULL));
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA);
    glutInitWindowPosition(100, 60);
    glutInitWindowSize(700, 760);
    glutCreateWindow("Snake Wars 2D");

    glClearColor(0.09f, 0.11f, 0.18f, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    SetTransformations();

    glutDisplayFunc(OnDisplay);
    glutReshapeFunc(OnReshape);
    glutKeyboardFunc(OnKeyPress);
    glutSpecialFunc(OnSpecialKeyPress);
    glutTimerFunc(210, OnTimer, 0);

    glutMainLoop();
}

int main(int argc, char* argv[]) {
    InitGraphics(argc, argv);
    return 0;
}
