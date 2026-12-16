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

enum GameState { STATE_MENU, STATE_PLAYING, STATE_PAUSED, STATE_ROUND_OVER, STATE_GAME_OVER };
GameState gameState = STATE_MENU;

int gameMode = 2;    // 1 = 1-Player (vs AI), 2 = 2-Player
int selectedMap = 0; // 0 = Open, 1 = Pillars, 2 = Corridors
int bestScore = 0;
int windowW = 800, windowH = 800;

int obstacles[GRID_SIZE][GRID_SIZE];

struct Snake {
    int x[MAX_LEN];
    int z[MAX_LEN];
    int length;
    int dir; // 0:+X(Right), 1:-Z(Up), 2:-X(Left), 3:+Z(Down)
    int dirQueue[2];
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

int appleX[2], appleZ[2];
int starX = -1, starZ = -1, starActive = 0, starTimer = 0;
float starAngle = 0.0f;

int pUpX = -1, pUpZ = -1, pUpType = 0, pUpActive = 0, pUpSpawnTimer = 0;
int roundNumber = 1;
char roundMessage[128] = "";

// In-Game Juice: 15-particle 3D burst + 3-frame screen-shake
struct Particle3D {
    float x, y, z, vx, vy, vz;
    float r, g, b;
    int life;
};
Particle3D particles[MAX_PARTICLES];
int shakeFrames = 0;

void PlayVoiceOver(const char* wavFile) {
    PlaySoundA(wavFile, NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT);
}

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

void SpawnParticles3D(float cx, float cy, float cz, float r, float g, float b) {
    for (int i = 0; i < 15; i++) {
        float ang = (2.0f * PI * i) / 15.0f;
        float spd = 0.14f + (rand() % 12) * 0.015f;
        particles[i].x = cx; particles[i].y = cy; particles[i].z = cz;
        particles[i].vx = cosf(ang) * spd;
        particles[i].vy = 0.12f + (rand() % 10) * 0.015f;
        particles[i].vz = sinf(ang) * spd;
        particles[i].r = r; particles[i].g = g; particles[i].b = b;
        particles[i].life = 10;
    }
}

void DrawText(float x, float y, const char* text, void* font = GLUT_BITMAP_HELVETICA_18) {
    glRasterPos2f(x, y);
    for (int i = 0; text[i] != '\0'; i++) {
        glutBitmapCharacter(font, text[i]);
    }
}

void BuildMap(int mapId) {
    for (int x = 0; x < GRID_SIZE; x++)
        for (int z = 0; z < GRID_SIZE; z++)
            obstacles[x][z] = 0;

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

bool IsCellFree(int cx, int cz) {
    if (cx < 0 || cx >= GRID_SIZE || cz < 0 || cz >= GRID_SIZE) return false;
    if (obstacles[cx][cz] != 0) return false;
    for (int i = 0; i < p1.length; i++) if (p1.x[i] == cx && p1.z[i] == cz) return false;
    for (int i = 0; i < p2.length; i++) if (p2.x[i] == cx && p2.z[i] == cz) return false;
    for (int i = 0; i < 2; i++) if (appleX[i] == cx && appleZ[i] == cz) return false;
    if (starActive && starX == cx && starZ == cz) return false;
    if (pUpActive && pUpX == cx && pUpZ == cz) return false;
    return true;
}

void SpawnFreeCell(int &outX, int &outZ) {
    int fx[MAX_LEN], fz[MAX_LEN], count = 0;
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int z = 0; z < GRID_SIZE; z++) {
            if (IsCellFree(x, z)) { fx[count] = x; fz[count] = z; count++; }
        }
    }
    if (count > 0) {
        int pick = rand() % count;
        outX = fx[pick];
        outZ = fz[pick];
    } else {
        outX = -1; outZ = -1;
    }
}

void InitRound() {
    BuildMap(selectedMap);

    p1.length = 4;
    for (int i = 0; i < p1.length; i++) { p1.x[i] = 6 - i; p1.z[i] = 25; }
    p1.dir = 0; p1.queueCount = 0; p1.applesEaten = 0; p1.powerUpsUsed = 0;
    p1.speedTimer = 0; p1.shieldActive = 0; p1.reverseTimer = 0; p1.alive = true;

    p2.length = 4;
    for (int i = 0; i < p2.length; i++) { p2.x[i] = 23 + i; p2.z[i] = 4; }
    p2.dir = 2; p2.queueCount = 0; p2.applesEaten = 0; p2.powerUpsUsed = 0;
    p2.speedTimer = 0; p2.shieldActive = 0; p2.reverseTimer = 0; p2.alive = true;

    appleX[0] = appleZ[0] = -1;
    appleX[1] = appleZ[1] = -1;
    starActive = 0; starTimer = 60;
    pUpActive = 0; pUpSpawnTimer = 45;
    shakeFrames = 0;
    for (int i = 0; i < MAX_PARTICLES; i++) particles[i].life = 0;

    SpawnFreeCell(appleX[0], appleZ[0]);
    SpawnFreeCell(appleX[1], appleZ[1]);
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

void EnqueueDir(Snake &s, int newDir) {
    if (s.reverseTimer > 0) newDir = (newDir + 2) % 4;
    int lastPlanned = (s.queueCount > 0) ? s.dirQueue[s.queueCount - 1] : s.dir;
    if (newDir == lastPlanned || (newDir + 2) % 4 == lastPlanned) return;
    if (s.queueCount < 2) s.dirQueue[s.queueCount++] = newDir;
}

bool WillCollide(int nx, int nz) {
    if (nx < 0 || nx >= GRID_SIZE || nz < 0 || nz >= GRID_SIZE) return true;
    if (obstacles[nx][nz] == 1) return true;
    for (int i = 0; i < p1.length; i++) if (p1.x[i] == nx && p1.z[i] == nz) return true;
    for (int i = 0; i < p2.length; i++) if (p2.x[i] == nx && p2.z[i] == nz) return true;
    return false;
}

int CountReachableCells(int sx, int sz) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qz[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    vis[sx][sz] = true;
    qx[tail] = sx; qz[tail] = sz; tail++;
    while (head < tail && tail < 120) {
        int cx = qx[head], cz = qz[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], nz = cz + dz[d];
            if (nx >= 0 && nx < GRID_SIZE && nz >= 0 && nz < GRID_SIZE && !vis[nx][nz] && !WillCollide(nx, nz)) {
                vis[nx][nz] = true;
                qx[tail] = nx; qz[tail] = nz; tail++;
            }
        }
    }
    return tail;
}

void ComputeAIMove() {
    int dx[4] = { 1, 0, -1, 0 };
    int dz[4] = { 0, -1, 0, 1 };

    int tx = appleX[0], tz = appleZ[0];
    int d0 = abs(p2.x[0] - appleX[0]) + abs(p2.z[0] - appleZ[0]);
    int d1 = abs(p2.x[0] - appleX[1]) + abs(p2.z[0] - appleZ[1]);
    if (d1 < d0) { tx = appleX[1]; tz = appleZ[1]; }
    if (starActive) {
        int ds = abs(p2.x[0] - starX) + abs(p2.z[0] - starZ);
        if (ds < d0 && ds < d1) { tx = starX; tz = starZ; }
    }

    int bestDir = p2.dir, bestRank = 999999;
    for (int d = 0; d < 4; d++) {
        if ((d + 2) % 4 == p2.dir) continue;
        int nx = p2.x[0] + dx[d], nz = p2.z[0] + dz[d];
        if (!WillCollide(nx, nz)) {
            int space = CountReachableCells(nx, nz);
            int dist = abs(nx - tx) + abs(nz - tz);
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
    int dz[4] = { 0, -1, 0, 1 };
    int nx = s.x[0] + dx[s.dir];
    int nz = s.z[0] + dz[s.dir];

    if (WillCollide(nx, nz)) {
        if (s.shieldActive) {
            s.shieldActive = 0;
            shakeFrames = 3;
            bool escaped = false;
            for (int d = 0; d < 4; d++) {
                if ((d + 2) % 4 == s.dir) continue;
                int tx = s.x[0] + dx[d], tz = s.z[0] + dz[d];
                if (!WillCollide(tx, tz)) { s.dir = d; nx = tx; nz = tz; escaped = true; break; }
            }
            if (!escaped) { s.alive = false; shakeFrames = 3; return; }
        } else {
            s.alive = false; shakeFrames = 3; return;
        }
    }

    for (int i = s.length; i > 0; i--) { s.x[i] = s.x[i - 1]; s.z[i] = s.z[i - 1]; }
    s.x[0] = nx; s.z[0] = nz;

    for (int i = 0; i < 2; i++) {
        if (nx == appleX[i] && nz == appleZ[i]) {
            if (s.length < MAX_LEN - 1) s.length++;
            s.score += 1; s.applesEaten++; s.totalApples++;
            if (s.length > s.maxLength) s.maxLength = s.length;
            if (s.score > bestScore) bestScore = s.score;
            SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 1.0f, 0.25f, 0.25f);
            PlayOverlapSFX("eat", "eat.wav");
            SpawnFreeCell(appleX[i], appleZ[i]);
        }
    }

    if (starActive && nx == starX && nz == starZ) {
        int grow = 3;
        while (grow-- > 0 && s.length < MAX_LEN - 1) {
            s.x[s.length] = s.x[s.length - 1]; s.z[s.length] = s.z[s.length - 1]; s.length++;
        }
        s.score += 3;
        if (s.length > s.maxLength) s.maxLength = s.length;
        if (s.score > bestScore) bestScore = s.score;
        SpawnParticles3D(nx + 0.5f, 0.6f, nz + 0.5f, 1.0f, 0.85f, 0.1f);
        PlayVoiceOver("vo_star.wav");
        starActive = 0; starTimer = 80;
    }

    if (pUpActive && nx == pUpX && nz == pUpZ) {
        s.powerUpsUsed++; s.totalPowerUps++;
        SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 0.2f, 0.9f, 1.0f);
        if (pUpType == 0) { s.speedTimer = 45; PlayVoiceOver("vo_speed.wav"); }
        else if (pUpType == 1) { s.shieldActive = 1; PlayVoiceOver("vo_shield.wav"); }
        else if (pUpType == 2) { opponent.reverseTimer = 40; PlayVoiceOver("vo_reverse.wav"); }
        pUpActive = 0; pUpSpawnTimer = 60;
    }
}

void DrawSnake3D(Snake &s, float r, float g, float b) {
    for (int i = 0; i < s.length; i++) {
        float shade = (i == 0) ? 1.0f : (0.9f - 0.3f * ((float)i / (s.length + 1)));
        glPushMatrix();
        glTranslatef(s.x[i] + 0.5f, 0.45f, s.z[i] + 0.5f);
        glColor3f(r * shade, g * shade, b * shade);
        glutSolidCube(i == 0 ? 0.92 : 0.82);

        if (i == 0 && s.shieldActive) {
            glColor3f(1.0f, 1.0f, 1.0f);
            glutWireCube(1.15);
        }

        if (i == 0) {
            float dx[4] = { 0.35f, 0.0f, -0.35f, 0.0f };
            float dz[4] = { 0.0f, -0.35f, 0.0f, 0.35f };
            glTranslatef(dx[s.dir], 0.38f, dz[s.dir]);
            glColor3f(1.0f, s.alive ? 1.0f : 0.1f, s.alive ? 1.0f : 0.1f);
            glutSolidSphere(0.16, 10, 10);
        }
        glPopMatrix();
    }
}

void Draw2DOverlay() {
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0.0, 100.0, 0.0, 100.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glColor4f(0.06f, 0.08f, 0.14f, 0.85f);
    glBegin(GL_QUADS);
    glVertex2f(0, 93); glVertex2f(100, 93); glVertex2f(100, 100); glVertex2f(0, 100);
    glEnd();

    char hud[128];
    glColor3f(0.3f, 0.95f, 0.4f);
    sprintf(hud, "P1(Green): %d | Rounds: %d/5 %s%s%s", p1.score, p1.roundsWon,
            p1.shieldActive ? "[SHIELD]" : "", p1.speedTimer > 0 ? "[FAST]" : "", p1.reverseTimer > 0 ? "[REV]" : "");
    DrawText(2.0f, 95.5f, hud, GLUT_BITMAP_HELVETICA_12);

    glColor3f(0.4f, 0.7f, 1.0f);
    sprintf(hud, "P2(%s): %d | Rounds: %d/5 %s%s%s", gameMode == 1 ? "AI" : "Blue", p2.score, p2.roundsWon,
            p2.shieldActive ? "[SHIELD]" : "", p2.speedTimer > 0 ? "[FAST]" : "", p2.reverseTimer > 0 ? "[REV]" : "");
    DrawText(52.0f, 95.5f, hud, GLUT_BITMAP_HELVETICA_12);

    if (gameState != STATE_PLAYING) {
        glColor4f(0.05f, 0.06f, 0.12f, 0.88f);
        glBegin(GL_QUADS);
        glVertex2f(15, 20); glVertex2f(85, 20); glVertex2f(85, 80); glVertex2f(15, 80);
        glEnd();

        char line[128];
        if (gameState == STATE_MENU) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(34.0f, 70.0f, "SNAKE WARS (3D BONUS)");
            glColor3f(1.0f, 1.0f, 1.0f);
            sprintf(line, "Mode [1/2]: %s", gameMode == 1 ? "1-Player (vs BFS AI)" : "2-Player (Arrows vs WASD)");
            DrawText(23.0f, 58.0f, line);
            const char* mapNames[3] = { "Map 1: Open Arena", "Map 2: Four Pillars", "Map 3: Twin Gates" };
            sprintf(line, "Map [M]: %s", mapNames[selectedMap]);
            DrawText(23.0f, 50.0f, line);
            glColor3f(0.3f, 0.95f, 0.4f);
            DrawText(30.0f, 36.0f, "Press ENTER or SPACE to Start");
        } else if (gameState == STATE_PAUSED) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(44.0f, 55.0f, "PAUSED");
            glColor3f(1.0f, 1.0f, 1.0f);
            DrawText(30.0f, 45.0f, "Press P to Resume or R to Restart");
        } else if (gameState == STATE_ROUND_OVER) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(28.0f, 68.0f, roundMessage);
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> Len:%d  Apples:%d  PowerUps:%d", p1.length, p1.applesEaten, p1.powerUpsUsed);
            DrawText(23.0f, 54.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> Len:%d  Apples:%d  PowerUps:%d", p2.length, p2.applesEaten, p2.powerUpsUsed);
            DrawText(23.0f, 46.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(1.0f, 1.0f, 1.0f);
            DrawText(32.0f, 32.0f, "Press SPACE for Next Round");
        } else if (gameState == STATE_GAME_OVER) {
            glColor3f(1.0f, 0.85f, 0.2f);
            DrawText(28.0f, 69.0f, p1.roundsWon >= WIN_ROUNDS ? "PLAYER 1 WINS THE MATCH!" : "PLAYER 2 WINS THE MATCH!");
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> MaxLen:%d  Apples:%d  PowerUps:%d  Score:%d", p1.maxLength, p1.totalApples, p1.totalPowerUps, p1.score);
            DrawText(18.0f, 56.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> MaxLen:%d  Apples:%d  PowerUps:%d  Score:%d", p2.maxLength, p2.totalApples, p2.totalPowerUps, p2.score);
            DrawText(18.0f, 48.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(1.0f, 1.0f, 1.0f);
            sprintf(line, "Best Score: %d", bestScore);
            DrawText(38.0f, 39.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f);
            DrawText(28.0f, 29.0f, "Press R for Rematch or M for Menu");
        }
    }

    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_DEPTH_TEST);
}

void OnDisplay() {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    gluLookAt(15.0, 28.0, 36.0, 15.0, 0.0, 15.0, 0.0, 1.0, 0.0);

    if (shakeFrames > 0) {
        float sx = ((rand() % 11) - 5) * 0.12f;
        float sz = ((rand() % 11) - 5) * 0.12f;
        glTranslatef(sx, 0.0f, sz);
    }

    glColor3f(0.11f, 0.13f, 0.22f);
    glBegin(GL_QUADS);
    glVertex3f(0.0f, 0.0f, 0.0f); glVertex3f(GRID_SIZE, 0.0f, 0.0f);
    glVertex3f(GRID_SIZE, 0.0f, GRID_SIZE); glVertex3f(0.0f, 0.0f, GRID_SIZE);
    glEnd();

    glColor3f(0.18f, 0.22f, 0.34f);
    glBegin(GL_LINES);
    for (int i = 0; i <= GRID_SIZE; i++) {
        glVertex3f((float)i, 0.02f, 0.0f); glVertex3f((float)i, 0.02f, (float)GRID_SIZE);
        glVertex3f(0.0f, 0.02f, (float)i); glVertex3f((float)GRID_SIZE, 0.02f, (float)i);
    }
    glEnd();

    glColor3f(0.45f, 0.48f, 0.6f);
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int z = 0; z < GRID_SIZE; z++) {
            if (obstacles[x][z]) {
                glPushMatrix();
                glTranslatef(x + 0.5f, 0.5f, z + 0.5f);
                glutSolidCube(0.95);
                glPopMatrix();
            }
        }
    }

    glColor3f(0.95f, 0.2f, 0.2f);
    for (int i = 0; i < 2; i++) {
        if (appleX[i] >= 0) {
            glPushMatrix();
            glTranslatef(appleX[i] + 0.5f, 0.45f, appleZ[i] + 0.5f);
            glutSolidSphere(0.4, 16, 16);
            glPopMatrix();
        }
    }

    if (starActive) {
        glPushMatrix();
        glTranslatef(starX + 0.5f, 0.6f, starZ + 0.5f);
        glRotatef(starAngle, 0.0f, 1.0f, 0.0f);
        glColor3f(1.0f, 0.85f, 0.1f);
        glutSolidOctahedron();
        glPopMatrix();
    }

    if (pUpActive) {
        glPushMatrix();
        glTranslatef(pUpX + 0.5f, 0.5f, pUpZ + 0.5f);
        glRotatef(starAngle, 0.0f, 1.0f, 0.0f);
        if (pUpType == 0) glColor3f(0.1f, 0.9f, 1.0f);
        else if (pUpType == 1) glColor3f(1.0f, 1.0f, 1.0f);
        else glColor3f(0.85f, 0.3f, 0.95f);
        glutSolidTorus(0.15, 0.32, 10, 16);
        glPopMatrix();
    }

    DrawSnake3D(p1, 0.2f, 0.88f, 0.35f);
    DrawSnake3D(p2, 0.25f, 0.55f, 0.98f);

    glPointSize(5.0f);
    glBegin(GL_POINTS);
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (particles[i].life > 0) {
            glColor3f(particles[i].r, particles[i].g, particles[i].b);
            glVertex3f(particles[i].x, particles[i].y, particles[i].z);
        }
    }
    glEnd();
    glPointSize(1.0f);

    Draw2DOverlay();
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
            particles[i].z += particles[i].vz;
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
            if (--starTimer <= 0) { SpawnFreeCell(starX, starZ); starActive = 1; starTimer = 70; }
        } else if (--starTimer <= 0) { starActive = 0; starTimer = 80; }

        if (!pUpActive && --pUpSpawnTimer <= 0) {
            SpawnFreeCell(pUpX, pUpZ); pUpType = rand() % 3; pUpActive = 1;
        }

        if (gameMode == 1) ComputeAIMove();
        StepSnake(p1, p2);
        StepSnake(p2, p1);

        if (p1.alive && p2.alive && p1.x[0] == p2.x[0] && p1.z[0] == p2.z[0]) {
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

void OnReshape(int w, int h) {
    if (h == 0) h = 1;
    windowW = w; windowH = h;
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(48.0, (double)w / (double)h, 1.0, 120.0);
}

void InitGraphics(int argc, char* argv[]) {
    srand((unsigned int)time(NULL));
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA | GLUT_DEPTH);
    glutInitWindowPosition(100, 60);
    glutInitWindowSize(windowW, windowH);
    glutCreateWindow("Snake Wars 3D (Bonus)");

    glClearColor(0.08f, 0.10f, 0.17f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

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
