#include <windows.h>
#include <mmsystem.h>
#include <gl/gl.h>
#include <gl/glut.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>

#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "glu32.lib")
#pragma comment(lib, "glut32.lib")
#pragma comment(lib, "winmm.lib")

#define GRID_SIZE 30
#define MAX_LEN 900
#define WIN_ROUNDS 5
#define PI 3.14159265f
#define MAX_PARTICLES 20
#define MAX_REPLAY_TICKS 600

enum GameState { STATE_MENU, STATE_PLAYING, STATE_PAUSED, STATE_ROUND_OVER, STATE_GAME_OVER, STATE_REPLAY };
GameState gameState = STATE_MENU;

int gameMode = 1;    // 1 = 1P vs AI, 2 = 2P (Arrows vs WASD)
int aiLevel = 3;     // 1 = Random Safe, 2 = BFS to Food, 3 = BFS + Flood-Fill
int selectedMap = 0; // 0 = Open Arena, 1 = Four Pillars, 2 = Twin Gates
int bestScore = 0;

int obstacles[GRID_SIZE][GRID_SIZE];

struct Snake {
    int x[MAX_LEN], y[MAX_LEN];
    int prevX[MAX_LEN], prevY[MAX_LEN];
    int length, dir;
    int dirQueue[2], queueCount;
    int score, roundsWon, applesEaten, powerUpsUsed, shieldsUsed, totalApples, totalPowerUps, totalShields, maxLength;
    int speedTimer, shieldActive, ghostTimer, reverseTimer;
    bool alive, active;
};

Snake snakes[3]; // 0=P1(Green), 1=P2(Blue), 2=AI-3(Orange in Mode 3)

int appleX[2], appleY[2];
int starX = -1, starY = -1, starActive = 0, starTimer = 0;
float starAngle = 0.0f;

// Pair of Portals
int portalAX = 4, portalAY = 15, portalBX = 25, portalBY = 15;

// Power-up: 0=Speed, 1=Shield, 2=Ghost(3s), 3=Reverse Opponent
int pUpX = -1, pUpY = -1, pUpType = 0, pUpActive = 0, pUpSpawnTimer = 0;
int roundNumber = 1;
char roundMessage[128] = "";

// Fixed-tick interpolation state (20ms render loop)
int logicAccumMs = 0;
int currentTickMs = 135;
float interpAlpha = 1.0f;
int animFrame = 0;

// Replay recording of last round moves
struct ReplayFrame {
    int sx[3][64], sy[3][64], slen[3], sdir[3];
    bool salive[3];
    int ax[2], ay[2], stx, sty, stact;
};
ReplayFrame replayFrames[MAX_REPLAY_TICKS];
int replayCount = 0, replayCursor = 0, replaySubTick = 0;

// Particles & Screen Shake
struct Particle { float x, y, vx, vy, r, g, b; int life; };
Particle particles[MAX_PARTICLES];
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

void SpawnParticles(float cx, float cy, float r, float g, float b) {
    for (int i = 0; i < 15; i++) {
        float ang = (2.0f * PI * i) / 15.0f;
        float spd = 0.10f + (rand() % 12) * 0.012f;
        particles[i].x = cx; particles[i].y = cy;
        particles[i].vx = cosf(ang) * spd; particles[i].vy = sinf(ang) * spd;
        particles[i].r = r; particles[i].g = g; particles[i].b = b;
        particles[i].life = 12;
    }
}

void DrawText(float x, float y, const char* text, void* font = GLUT_BITMAP_HELVETICA_18) {
    glRasterPos2f(x, y);
    for (int i = 0; text[i] != '\0'; i++) glutBitmapCharacter(font, text[i]);
}

void DrawCircle(float cx, float cy, float r, int segments = 18) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int i = 0; i <= segments; i++) {
        float a = 2.0f * PI * i / segments;
        glVertex2f(cx + r * cosf(a), cy + r * sinf(a));
    }
    glEnd();
}

void DrawRing(float cx, float cy, float r, int segments = 20) {
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < segments; i++) {
        float a = 2.0f * PI * i / segments;
        glVertex2f(cx + r * cosf(a), cy + r * sinf(a));
    }
    glEnd();
}

void DrawArc(float cx, float cy, float r, float startDeg, float endDeg) {
    glBegin(GL_LINE_STRIP);
    for (int i = 0; i <= 16; i++) {
        float rad = (startDeg + (endDeg - startDeg) * i / 16.0f) * PI / 180.0f;
        glVertex2f(cx + r * cosf(rad), cy + r * sinf(rad));
    }
    glEnd();
}

// Flood-fill validator ensuring every free cell is reachable
bool ValidateMapFloodFill() {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qy[MAX_LEN], head = 0, tail = 0, freeTotal = 0, sx = -1, sy = -1;
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int y = 0; y < GRID_SIZE; y++) {
            if (obstacles[x][y] == 0) { freeTotal++; if (sx == -1) { sx = x; sy = y; } }
        }
    }
    if (sx == -1) return false;
    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    vis[sx][sy] = true; qx[tail] = sx; qy[tail] = sy; tail++;
    while (head < tail) {
        int cx = qx[head], cy = qy[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (nx >= 0 && nx < GRID_SIZE && ny >= 0 && ny < GRID_SIZE && !vis[nx][ny] && obstacles[nx][ny] == 0) {
                vis[nx][ny] = true; qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    return tail == freeTotal;
}

void BuildMap(int mapId) {
    for (int x = 0; x < GRID_SIZE; x++)
        for (int y = 0; y < GRID_SIZE; y++)
            obstacles[x][y] = 0;

    if (mapId == 1) {
        for (int i = 7; i <= 9; i++) for (int j = 7; j <= 9; j++) {
            obstacles[i][j] = obstacles[GRID_SIZE - 1 - i][j] = 1;
            obstacles[i][GRID_SIZE - 1 - j] = obstacles[GRID_SIZE - 1 - i][GRID_SIZE - 1 - j] = 1;
        }
    } else if (mapId == 2) {
        for (int x = 9; x < 21; x++) if (x != 14 && x != 15) obstacles[x][10] = obstacles[x][19] = 1;
    } else if (mapId == 3) {
        for (int k = 0; k < 45; k++) {
            int rx = 2 + rand() % (GRID_SIZE - 4), ry = 2 + rand() % (GRID_SIZE - 4);
            if ((rx < 9 && ry < 7) || (rx > 20 && ry > 22) || (rx < 9 && ry > 22)) continue;
            obstacles[rx][ry] = 1;
            if (!ValidateMapFloodFill()) obstacles[rx][ry] = 0;
        }
    }
}

bool IsCellFree(int cx, int cy) {
    if (cx < 0 || cx >= GRID_SIZE || cy < 0 || cy >= GRID_SIZE) return false;
    if (obstacles[cx][cy] == 1) return false;
    if ((cx == portalAX && cy == portalAY) || (cx == portalBX && cy == portalBY)) return false;
    for (int s = 0; s < 3; s++) if (snakes[s].active)
        for (int i = 0; i < snakes[s].length; i++) if (snakes[s].x[i] == cx && snakes[s].y[i] == cy) return false;
    for (int i = 0; i < 2; i++) if (appleX[i] == cx && appleY[i] == cy) return false;
    if (starActive && starX == cx && starY == cy) return false;
    if (pUpActive && pUpX == cx && pUpY == cy) return false;
    return true;
}

void SpawnFreeCell(int &outX, int &outY) {
    int tries = 0;
    do { outX = rand() % GRID_SIZE; outY = rand() % GRID_SIZE; tries++; } while (!IsCellFree(outX, outY) && tries < 500);
}

void ResetSnake(int idx, int sx, int sy, int dir, bool active) {
    Snake &s = snakes[idx];
    s.active = active; s.alive = active; s.length = 4; s.dir = dir; s.queueCount = 0;
    s.applesEaten = s.powerUpsUsed = s.shieldsUsed = s.speedTimer = s.shieldActive = s.ghostTimer = s.reverseTimer = 0;
    int dx = (dir == 0) ? -1 : (dir == 2 ? 1 : 0);
    int dy = (dir == 1) ? -1 : (dir == 3 ? 1 : 0);
    for (int i = 0; i < s.length; i++) {
        s.x[i] = s.prevX[i] = sx + dx * i;
        s.y[i] = s.prevY[i] = sy + dy * i;
    }
}

void RecordReplayFrame() {
    if (replayCount >= MAX_REPLAY_TICKS) return;
    ReplayFrame &rf = replayFrames[replayCount++];
    for (int s = 0; s < 3; s++) {
        rf.slen[s] = snakes[s].length < 64 ? snakes[s].length : 64;
        rf.sdir[s] = snakes[s].dir; rf.salive[s] = snakes[s].alive && snakes[s].active;
        for (int i = 0; i < rf.slen[s]; i++) { rf.sx[s][i] = snakes[s].x[i]; rf.sy[s][i] = snakes[s].y[i]; }
    }
    rf.ax[0] = appleX[0]; rf.ay[0] = appleY[0];
    rf.ax[1] = appleX[1]; rf.ay[1] = appleY[1];
    rf.stx = starX; rf.sty = starY; rf.stact = starActive;
}

void InitRound() {
    BuildMap(selectedMap);
    ResetSnake(0, 6, 4, 0, true);
    ResetSnake(1, 23, 25, 2, true);
    ResetSnake(2, 6, 25, 3, gameMode == 3);

    SpawnFreeCell(portalAX, portalAY);
    SpawnFreeCell(portalBX, portalBY);
    appleX[0] = appleY[0] = appleX[1] = appleY[1] = -1;
    starActive = 0; starTimer = 60; pUpActive = 0; pUpSpawnTimer = 45;
    shakeFrames = 0; replayCount = 0; logicAccumMs = 0; interpAlpha = 1.0f;
    for (int i = 0; i < MAX_PARTICLES; i++) particles[i].life = 0;

    SpawnFreeCell(appleX[0], appleY[0]);
    SpawnFreeCell(appleX[1], appleY[1]);
    RecordReplayFrame();
    PlayVoiceOver("vo_round_start.wav");
    PlayOverlapSFX("bgm", "bgm.mp3");
}

void StartNewMatch() {
    for (int i = 0; i < 3; i++) {
        snakes[i].score = 0; snakes[i].roundsWon = 0;
        snakes[i].totalApples = 0; snakes[i].totalPowerUps = 0; snakes[i].totalShields = 0; snakes[i].maxLength = 4;
    }
    roundNumber = 1;
    InitRound();
    gameState = STATE_PLAYING;
}

void EnqueueDir(Snake &s, int newDir) {
    if (s.reverseTimer > 0) newDir = (newDir + 2) % 4;
    int last = (s.queueCount > 0) ? s.dirQueue[s.queueCount - 1] : s.dir;
    if (newDir == last || (newDir + 2) % 4 == last) return;
    if (s.queueCount < 2) s.dirQueue[s.queueCount++] = newDir;
}

bool WillCollide(int nx, int ny, bool isGhost) {
    if (nx < 0 || nx >= GRID_SIZE || ny < 0 || ny >= GRID_SIZE) return true;
    if (obstacles[nx][ny] == 1) return true;
    if (!isGhost) {
        for (int s = 0; s < 3; s++) if (snakes[s].active && snakes[s].alive)
            for (int i = 0; i < snakes[s].length; i++) if (snakes[s].x[i] == nx && snakes[s].y[i] == ny) return true;
    }
    return false;
}

int BFSDistToFood(int sx, int sy, bool isGhost) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qy[MAX_LEN], qd[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    vis[sx][sy] = true; qx[tail] = sx; qy[tail] = sy; qd[tail] = 1; tail++;
    while (head < tail) {
        int cx = qx[head], cy = qy[head], cd = qd[head]; head++;
        if ((cx == appleX[0] && cy == appleY[0]) || (cx == appleX[1] && cy == appleY[1]) || (starActive && cx == starX && cy == starY)) return cd;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (nx >= 0 && nx < GRID_SIZE && ny >= 0 && ny < GRID_SIZE && !vis[nx][ny] && !WillCollide(nx, ny, isGhost)) {
                vis[nx][ny] = true; qx[tail] = nx; qy[tail] = ny; qd[tail] = cd + 1; tail++;
            }
        }
    }
    return 9999;
}

int CountReachableCells(int sx, int sy, bool isGhost) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qy[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    vis[sx][sy] = true; qx[tail] = sx; qy[tail] = sy; tail++;
    while (head < tail && tail < 120) {
        int cx = qx[head], cy = qy[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (nx >= 0 && nx < GRID_SIZE && ny >= 0 && ny < GRID_SIZE && !vis[nx][ny] && !WillCollide(nx, ny, isGhost)) {
                vis[nx][ny] = true; qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    return tail;
}

void ComputeAIMove(Snake &ai) {
    if (!ai.active || !ai.alive) return;
    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    int safeDirs[4], safeCount = 0;
    bool ghost = ai.ghostTimer > 0;
    for (int d = 0; d < 4; d++) {
        if ((d + 2) % 4 == ai.dir) continue;
        if (!WillCollide(ai.x[0] + dx[d], ai.y[0] + dy[d], ghost)) safeDirs[safeCount++] = d;
    }
    if (safeCount == 0) return;
    if (aiLevel == 1) { ai.dir = safeDirs[rand() % safeCount]; return; }

    int bestDir = safeDirs[0], bestRank = 999999;
    for (int i = 0; i < safeCount; i++) {
        int d = safeDirs[i], nx = ai.x[0] + dx[d], ny = ai.y[0] + dy[d];
        int bfsDist = BFSDistToFood(nx, ny, ghost);
        int penalty = 0;
        if (aiLevel == 3) {
            int space = CountReachableCells(nx, ny, ghost);
            if (space < ai.length + 4) penalty = (200 - space) * 20;
        }
        if (bfsDist + penalty < bestRank) { bestRank = bfsDist + penalty; bestDir = d; }
    }
    ai.dir = bestDir;
}

void StepSnake(int idx) {
    Snake &s = snakes[idx];
    if (!s.active || !s.alive) return;
    if (s.queueCount > 0) { s.dir = s.dirQueue[0]; s.dirQueue[0] = s.dirQueue[1]; s.queueCount--; }

    for (int i = 0; i < s.length; i++) { s.prevX[i] = s.x[i]; s.prevY[i] = s.y[i]; }

    int dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    int nx = s.x[0] + dx[s.dir], ny = s.y[0] + dy[s.dir];

    // Portal teleportation
    if (nx == portalAX && ny == portalAY) { nx = portalBX; ny = portalBY; SpawnParticles(nx + 0.5f, ny + 0.5f, 0.2f, 0.9f, 1.0f); }
    else if (nx == portalBX && ny == portalBY) { nx = portalAX; ny = portalAY; SpawnParticles(nx + 0.5f, ny + 0.5f, 0.9f, 0.3f, 1.0f); }

    if (WillCollide(nx, ny, s.ghostTimer > 0)) {
        if (s.shieldActive) {
            s.shieldActive = 0; shakeFrames = 3;
            bool escaped = false;
            for (int d = 0; d < 4; d++) {
                if ((d + 2) % 4 == s.dir) continue;
                int tx = s.x[0] + dx[d], ty = s.y[0] + dy[d];
                if (!WillCollide(tx, ty, false)) { s.dir = d; nx = tx; ny = ty; escaped = true; break; }
            }
            if (!escaped) { s.alive = false; return; }
        } else { s.alive = false; shakeFrames = 3; return; }
    }

    for (int i = s.length; i > 0; i--) { s.x[i] = s.x[i - 1]; s.y[i] = s.y[i - 1]; }
    s.x[0] = nx; s.y[0] = ny;

    for (int i = 0; i < 2; i++) {
        if (nx == appleX[i] && ny == appleY[i]) {
            if (s.length < MAX_LEN - 1) { s.prevX[s.length] = s.x[s.length - 1]; s.prevY[s.length] = s.y[s.length - 1]; s.length++; }
            s.score += 1; s.applesEaten++; s.totalApples++;
            if (s.score > bestScore) bestScore = s.score;
            SpawnParticles(nx + 0.5f, ny + 0.5f, 1.0f, 0.25f, 0.25f);
            PlayOverlapSFX("eat", "eat.wav");
            SpawnFreeCell(appleX[i], appleY[i]);
        }
    }

    if (starActive && nx == starX && ny == starY) {
        int grow = 3;
        while (grow-- > 0 && s.length < MAX_LEN - 1) {
            s.x[s.length] = s.prevX[s.length] = s.x[s.length - 1];
            s.y[s.length] = s.prevY[s.length] = s.y[s.length - 1]; s.length++;
        }
        s.score += 3; if (s.score > bestScore) bestScore = s.score;
        SpawnParticles(nx + 0.5f, ny + 0.5f, 1.0f, 0.85f, 0.1f);
        PlayVoiceOver("vo_star.wav");
        starActive = 0; starTimer = 80;
    }

    if (pUpActive && nx == pUpX && ny == pUpY) {
        s.powerUpsUsed++; s.totalPowerUps++;
        SpawnParticles(nx + 0.5f, ny + 0.5f, 0.2f, 0.9f, 1.0f);
        if (pUpType == 0) { s.speedTimer = 45; PlayVoiceOver("vo_speed.wav"); }
        else if (pUpType == 1) { s.shieldActive = 1; s.shieldsUsed++; s.totalShields++; PlayVoiceOver("vo_shield.wav"); }
        else if (pUpType == 2) { s.ghostTimer = 25; }
        else {
            for (int k = 0; k < 3; k++) if (k != idx && snakes[k].active) snakes[k].reverseTimer = 40;
            PlayVoiceOver("vo_reverse.wav");
        }
        pUpActive = 0; pUpSpawnTimer = 60;
    }
}

void DrawSnakeInterpolated(Snake &s, float r, float g, float b) {
    if (!s.active) return;
    float alpha = (gameState == STATE_PLAYING) ? interpAlpha : 1.0f;

    for (int i = 1; i < s.length; i++) {
        bool portalJump = (abs(s.x[i] - s.prevX[i]) > 1 || abs(s.y[i] - s.prevY[i]) > 1);
        float ix = portalJump ? (float)s.x[i] : s.prevX[i] + (s.x[i] - s.prevX[i]) * alpha;
        float iy = portalJump ? (float)s.y[i] : s.prevY[i] + (s.y[i] - s.prevY[i]) * alpha;
        float shade = 1.0f - 0.35f * ((float)i / (s.length + 1));
        glColor4f(r * shade, g * shade, b * shade, s.ghostTimer > 0 ? 0.45f : 1.0f);
        glBegin(GL_QUADS);
        glVertex2f(ix + 0.08f, iy + 0.08f); glVertex2f(ix + 0.92f, iy + 0.08f);
        glVertex2f(ix + 0.92f, iy + 0.92f); glVertex2f(ix + 0.08f, iy + 0.92f);
        glEnd();
    }

    bool headJump = (abs(s.x[0] - s.prevX[0]) > 1 || abs(s.y[0] - s.prevY[0]) > 1);
    float hx = headJump ? (float)s.x[0] : s.prevX[0] + (s.x[0] - s.prevX[0]) * alpha;
    float hy = headJump ? (float)s.y[0] : s.prevY[0] + (s.y[0] - s.prevY[0]) * alpha;

    glColor4f(r, g, b, s.ghostTimer > 0 ? 0.55f : 1.0f);
    glBegin(GL_QUADS);
    glVertex2f(hx + 0.03f, hy + 0.03f); glVertex2f(hx + 0.97f, hy + 0.03f);
    glVertex2f(hx + 0.97f, hy + 0.97f); glVertex2f(hx + 0.03f, hy + 0.97f);
    glEnd();

    float cx = hx + 0.5f, cy = hy + 0.5f;
    if (s.shieldActive) { glColor3f(1, 1, 1); glLineWidth(2.0f); DrawRing(cx, cy, 0.62f); glLineWidth(1.0f); }
    if (s.reverseTimer > 0) { glColor3f(0.85f, 0.3f, 0.95f); glLineWidth(2.0f); DrawRing(cx, cy, 0.68f); glLineWidth(1.0f); }

    float dx[4] = { 1, 0, -1, 0 }, dy[4] = { 0, 1, 0, -1 };
    float px = -dy[s.dir], py = dx[s.dir];
    if (s.alive) {
        // Two expressive eyes
        for (int e = -1; e <= 1; e += 2) {
            float ex = cx + dx[s.dir] * 0.18f + px * 0.22f * e;
            float ey = cy + dy[s.dir] * 0.18f + py * 0.22f * e;
            glColor3f(1, 1, 1); DrawCircle(ex, ey, 0.13f, 10);
            glColor3f(0, 0, 0); DrawCircle(ex + dx[s.dir] * 0.04f, ey + dy[s.dir] * 0.04f, 0.06f, 8);
        }
        // Flicking forked tongue
        if ((animFrame / 8) % 2 == 0) {
            glColor3f(1.0f, 0.2f, 0.25f);
            glLineWidth(2.0f);
            float tx = cx + dx[s.dir] * 0.48f, ty = cy + dy[s.dir] * 0.48f;
            float tipX = tx + dx[s.dir] * 0.28f, tipY = ty + dy[s.dir] * 0.28f;
            glBegin(GL_LINES);
            glVertex2f(tx, ty); glVertex2f(tipX, tipY);
            glVertex2f(tipX, tipY); glVertex2f(tipX + dx[s.dir] * 0.14f + px * 0.12f, tipY + dy[s.dir] * 0.14f + py * 0.12f);
            glVertex2f(tipX, tipY); glVertex2f(tipX + dx[s.dir] * 0.14f - px * 0.12f, tipY + dy[s.dir] * 0.14f - py * 0.12f);
            glEnd();
            glLineWidth(1.0f);
        }
    } else {
        glColor3f(1, 1, 1); DrawCircle(cx - 0.18f, cy + 0.18f, 0.09f); DrawCircle(cx + 0.18f, cy + 0.18f, 0.09f);
        glColor3f(1, 0.2f, 0.2f); glLineWidth(2.0f); DrawArc(cx, cy - 0.26f, 0.22f, 20, 160); glLineWidth(1.0f);
    }
}

void DrawCenteredBox(float x1, float y1, float x2, float y2) {
    glColor4f(0.05f, 0.07f, 0.14f, 0.96f);
    glBegin(GL_QUADS); glVertex2f(x1, y1); glVertex2f(x2, y1); glVertex2f(x2, y2); glVertex2f(x1, y2); glEnd();
    glColor3f(0.25f, 0.72f, 0.95f);
    glLineWidth(2.0f);
    glBegin(GL_LINE_LOOP); glVertex2f(x1, y1); glVertex2f(x2, y1); glVertex2f(x2, y2); glVertex2f(x1, y2); glEnd();
    glLineWidth(1.0f);
}

void OnDisplay() {
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    if (shakeFrames > 0 && gameState == STATE_PLAYING)
        glTranslatef(((rand() % 11) - 5) * 0.08f, ((rand() % 11) - 5) * 0.08f, 0);

    // Subtle checkerboard arena floor
    for (int x = 0; x < GRID_SIZE; x++) {
        for (int y = 0; y < GRID_SIZE; y++) {
            if ((x + y) % 2 == 0) glColor3f(0.09f, 0.11f, 0.18f);
            else glColor3f(0.11f, 0.13f, 0.21f);
            glBegin(GL_QUADS);
            glVertex2f((float)x, (float)y); glVertex2f((float)x + 1, (float)y);
            glVertex2f((float)x + 1, (float)y + 1); glVertex2f((float)x, (float)y + 1);
            glEnd();
        }
    }

    if (gameState != STATE_MENU) {
        // Obstacles
        for (int x = 0; x < GRID_SIZE; x++) for (int y = 0; y < GRID_SIZE; y++) if (obstacles[x][y]) {
            glColor3f(0.38f, 0.42f, 0.54f);
            glBegin(GL_QUADS);
            glVertex2f(x + 0.05f, y + 0.05f); glVertex2f(x + 0.95f, y + 0.05f);
            glVertex2f(x + 0.95f, y + 0.95f); glVertex2f(x + 0.05f, y + 0.95f);
            glEnd();
            glColor3f(0.55f, 0.60f, 0.72f);
            glBegin(GL_LINE_LOOP);
            glVertex2f(x + 0.05f, y + 0.05f); glVertex2f(x + 0.95f, y + 0.05f);
            glVertex2f(x + 0.95f, y + 0.95f); glVertex2f(x + 0.05f, y + 0.95f);
            glEnd();
        }

        // Animated Portals
        float pulse = 0.36f + 0.06f * sinf(animFrame * 0.18f);
        glColor3f(0.08f, 0.85f, 1.0f); DrawCircle(portalAX + 0.5f, portalAY + 0.5f, pulse);
        glColor3f(0.85f, 0.98f, 1.0f); DrawRing(portalAX + 0.5f, portalAY + 0.5f, 0.46f);
        glColor3f(0.88f, 0.22f, 1.0f); DrawCircle(portalBX + 0.5f, portalBY + 0.5f, pulse);
        glColor3f(0.98f, 0.82f, 1.0f); DrawRing(portalBX + 0.5f, portalBY + 0.5f, 0.46f);

        if (gameState == STATE_REPLAY) {
            ReplayFrame &rf = replayFrames[replayCursor];
            float cols[3][3] = { {0.2f, 0.88f, 0.35f}, {0.25f, 0.55f, 0.98f}, {1.0f, 0.6f, 0.15f} };
            glColor3f(0.95f, 0.22f, 0.22f);
            for (int i = 0; i < 2; i++) if (rf.ax[i] >= 0) DrawCircle(rf.ax[i] + 0.5f, rf.ay[i] + 0.5f, 0.36f);
            if (rf.stact) { glColor3f(1.0f, 0.85f, 0.1f); DrawCircle(rf.stx + 0.5f, rf.sty + 0.5f, 0.4f); }
            for (int s = 0; s < 3; s++) if (rf.salive[s]) {
                glColor3f(cols[s][0], cols[s][1], cols[s][2]);
                for (int i = 0; i < rf.slen[s]; i++) {
                    glBegin(GL_QUADS);
                    glVertex2f(rf.sx[s][i] + 0.08f, rf.sy[s][i] + 0.08f); glVertex2f(rf.sx[s][i] + 0.92f, rf.sy[s][i] + 0.08f);
                    glVertex2f(rf.sx[s][i] + 0.92f, rf.sy[s][i] + 0.92f); glVertex2f(rf.sx[s][i] + 0.08f, rf.sy[s][i] + 0.92f);
                    glEnd();
                }
            }
        } else {
            // Styled Red Apples with leaf
            for (int i = 0; i < 2; i++) if (appleX[i] >= 0) {
                float ax = appleX[i] + 0.5f, ay = appleY[i] + 0.46f;
                glColor3f(0.95f, 0.18f, 0.20f); DrawCircle(ax, ay, 0.38f);
                glColor3f(1.0f, 0.6f, 0.6f); DrawCircle(ax - 0.12f, ay + 0.12f, 0.09f, 8);
                glColor3f(0.25f, 0.9f, 0.35f);
                glBegin(GL_TRIANGLES); glVertex2f(ax, ay + 0.32f); glVertex2f(ax + 0.22f, ay + 0.52f); glVertex2f(ax + 0.06f, ay + 0.54f); glEnd();
            }

            if (starActive) {
                glPushMatrix(); glTranslatef(starX + 0.5f, starY + 0.5f, 0); glRotatef(starAngle, 0, 0, 1);
                glColor3f(1.0f, 0.85f, 0.1f);
                glBegin(GL_TRIANGLES);
                glVertex2f(0, 0.46f); glVertex2f(-0.38f, -0.25f); glVertex2f(0.38f, -0.25f);
                glVertex2f(0, -0.46f); glVertex2f(-0.38f, 0.25f); glVertex2f(0.38f, 0.25f);
                glEnd(); glPopMatrix();
            }

            if (pUpActive) {
                const char* pChar = "S";
                if (pUpType == 0) { glColor3f(0.1f, 0.9f, 1.0f); pChar = "S"; }
                else if (pUpType == 1) { glColor3f(0.95f, 0.95f, 1.0f); pChar = "H"; }
                else if (pUpType == 2) { glColor3f(0.5f, 0.98f, 0.82f); pChar = "G"; }
                else { glColor3f(0.85f, 0.3f, 0.95f); pChar = "R"; }
                glBegin(GL_POLYGON);
                glVertex2f(pUpX + 0.5f, pUpY + 0.94f); glVertex2f(pUpX + 0.94f, pUpY + 0.5f);
                glVertex2f(pUpX + 0.5f, pUpY + 0.06f); glVertex2f(pUpX + 0.06f, pUpY + 0.5f);
                glEnd();
                glColor3f(0.05f, 0.06f, 0.1f);
                DrawText(pUpX + 0.32f, pUpY + 0.32f, pChar, GLUT_BITMAP_HELVETICA_12);
            }

            DrawSnakeInterpolated(snakes[0], 0.2f, 0.88f, 0.35f);
            DrawSnakeInterpolated(snakes[1], 0.25f, 0.55f, 0.98f);
            DrawSnakeInterpolated(snakes[2], 1.0f, 0.6f, 0.15f);
        }

        glPointSize(5.0f); glBegin(GL_POINTS);
        for (int i = 0; i < MAX_PARTICLES; i++) if (particles[i].life > 0) {
            glColor3f(particles[i].r, particles[i].g, particles[i].b);
            glVertex2f(particles[i].x, particles[i].y);
        }
        glEnd(); glPointSize(1.0f);
    }

    // Top HUD Bar
    glLoadIdentity();
    glColor3f(0.06f, 0.08f, 0.15f);
    glBegin(GL_QUADS); glVertex2f(0, 30); glVertex2f(30, 30); glVertex2f(30, 33); glVertex2f(0, 33); glEnd();
    glColor3f(0.25f, 0.72f, 0.95f);
    glBegin(GL_LINES); glVertex2f(0, 30); glVertex2f(30, 30); glEnd();

    char hud[180];
    glColor3f(0.3f, 0.95f, 0.4f);
    sprintf(hud, "P1:%d R:%d/5 %s%s%s", snakes[0].score, snakes[0].roundsWon,
            snakes[0].shieldActive ? "[SHD]" : "",
            snakes[0].ghostTimer > 0 ? "[GH]" : "",
            snakes[0].speedTimer > 0 ? "[SPD]" : "");
    DrawText(0.4f, 31.2f, hud, GLUT_BITMAP_HELVETICA_12);

    glColor3f(0.4f, 0.7f, 1.0f);
    sprintf(hud, "P2:%d R:%d/5 %s%s", snakes[1].score, snakes[1].roundsWon,
            snakes[1].ghostTimer > 0 ? "[GH]" : "", snakes[1].reverseTimer > 0 ? "[REV]" : "");
    DrawText(10.5f, 31.2f, hud, GLUT_BITMAP_HELVETICA_12);

    glColor3f(1.0f, 0.85f, 0.25f);
    if (gameMode == 3)
        sprintf(hud, "P3:%d R:%d/5 | Best:%d", snakes[2].score, snakes[2].roundsWon, bestScore);
    else
        sprintf(hud, "Rnd:%d | Best:%d %s", roundNumber, bestScore, gameState == STATE_REPLAY ? "[REPLAY]" : "");
    DrawText(20.5f, 31.2f, hud, GLUT_BITMAP_HELVETICA_12);

    if (gameState != STATE_PLAYING && gameState != STATE_REPLAY) {
        DrawCenteredBox(2.2f, 3.2f, 27.8f, 26.8f);
        char line[160];
        if (gameState == STATE_MENU) {
            glColor3f(1, 0.85f, 0.2f); DrawText(9.5f, 23.6f, "SNAKE WARS (2D)");
            glColor3f(1, 1, 1);
            const char* mNames[2] = { "1-Player vs AI (Arrows)", "2-Player (Arrows vs WASD)" };
            sprintf(line, "Mode [1/2]: %s", mNames[gameMode - 1]); DrawText(4.0f, 20.2f, line, GLUT_BITMAP_HELVETICA_12);
            const char* mapN[3] = { "Open Arena", "Four Pillars", "Twin Gates" };
            sprintf(line, "Map  [M]:   %s  (1/3: Open | 2/3: Pillars | 3/3: Gates)", mapN[selectedMap]);
            DrawText(4.0f, 17.6f, line, GLUT_BITMAP_HELVETICA_12);
            const char* aNames[3] = { "L1 Random Safe", "L2 BFS to Food", "L3 BFS + Flood-Fill" };
            sprintf(line, "AI   [A]:   %s", aNames[aiLevel - 1]); DrawText(4.0f, 15.0f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.75f, 0.82f, 0.95f);
            DrawText(4.0f, 11.8f, "PowerUps: [S] Speed  [H] Shield  [G] Ghost 3s  [R] Reverse", GLUT_BITMAP_HELVETICA_12);
            DrawText(4.0f, 9.6f, "Keys: Arrows / WASD  |  P=Pause  |  R=Restart  |  V=Replay", GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f); DrawText(7.4f, 5.6f, "Press ENTER or SPACE to Start");
        } else if (gameState == STATE_PAUSED) {
            glColor3f(1, 0.85f, 0.2f); DrawText(12.2f, 17.0f, "PAUSED");
            glColor3f(1, 1, 1); DrawText(8.2f, 13.5f, "Press P to Resume or R to Restart", GLUT_BITMAP_HELVETICA_12);
        } else if (gameState == STATE_ROUND_OVER) {
            glColor3f(1, 0.85f, 0.2f); DrawText(7.5f, 22.8f, roundMessage);
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> Len:%d  Apples:%d  PowerUps:%d", snakes[0].length, snakes[0].applesEaten, snakes[0].powerUpsUsed);
            DrawText(4.2f, 18.5f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> Len:%d  Apples:%d  PowerUps:%d", snakes[1].length, snakes[1].applesEaten, snakes[1].powerUpsUsed);
            DrawText(4.2f, 15.8f, line, GLUT_BITMAP_HELVETICA_12);
            if (gameMode == 3) {
                glColor3f(1.0f, 0.6f, 0.15f);
                sprintf(line, "P3 -> Len:%d  Apples:%d  PowerUps:%d", snakes[2].length, snakes[2].applesEaten, snakes[2].powerUpsUsed);
                DrawText(4.2f, 13.1f, line, GLUT_BITMAP_HELVETICA_12);
            }
            glColor3f(1, 1, 1); DrawText(6.0f, 8.0f, "SPACE: Next Round  |  V: Watch Replay", GLUT_BITMAP_HELVETICA_12);
        } else if (gameState == STATE_GAME_OVER) {
            int winIdx = (snakes[1].roundsWon > snakes[0].roundsWon) ? 1 : 0;
            const char* winName = (winIdx == 0) ? "PLAYER 1" : (gameMode == 1 ? "AI" : "PLAYER 2");
            glColor3f(1, 0.85f, 0.2f);
            sprintf(line, "MATCH COMPLETE! %s WINS! (5 ROUNDS)", winName);
            DrawText(4.2f, 23.4f, line);

            // Player 1 Stats
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "PLAYER 1  (Rounds: %d/5 | Score: %d)", snakes[0].roundsWon, snakes[0].score);
            DrawText(3.6f, 19.6f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(1.0f, 0.62f, 0.18f); // Orange: Length
            sprintf(line, "Length: %d (Max: %d)", snakes[0].length, snakes[0].maxLength);
            DrawText(4.4f, 17.6f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.98f, 0.30f, 0.30f); // Red: Apples
            sprintf(line, "Apples: %d", snakes[0].totalApples);
            DrawText(13.8f, 17.6f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.35f, 0.88f, 1.0f);  // Light Blue: Shields
            sprintf(line, "Shields: %d", snakes[0].totalShields);
            DrawText(20.2f, 17.6f, line, GLUT_BITMAP_HELVETICA_12);

            // Player 2 / AI Stats
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "%s  (Rounds: %d/5 | Score: %d)", gameMode == 1 ? "AI" : "PLAYER 2", snakes[1].roundsWon, snakes[1].score);
            DrawText(3.6f, 14.4f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.78f, 0.48f, 1.0f); // Purple: Length
            sprintf(line, "Length: %d (Max: %d)", snakes[1].length, snakes[1].maxLength);
            DrawText(4.4f, 12.4f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.98f, 0.30f, 0.30f); // Red: Apples
            sprintf(line, "Apples: %d", snakes[1].totalApples);
            DrawText(13.8f, 12.4f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.35f, 0.88f, 1.0f);  // Light Blue: Shields
            sprintf(line, "Shields: %d", snakes[1].totalShields);
            DrawText(20.2f, 12.4f, line, GLUT_BITMAP_HELVETICA_12);

            glColor3f(1, 1, 1);
            sprintf(line, "Best Score: %d", bestScore);
            DrawText(11.2f, 9.2f, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f); DrawText(6.5f, 6.0f, "R: Rematch  |  V: Replay  |  M: Menu", GLUT_BITMAP_HELVETICA_12);
        }
    }
    glutSwapBuffers();
}

void OnTimer(int value) {
    animFrame++;
    starAngle += 5.0f; if (starAngle >= 360.0f) starAngle -= 360.0f;
    if (shakeFrames > 0) shakeFrames--;
    for (int i = 0; i < MAX_PARTICLES; i++) if (particles[i].life > 0) {
        particles[i].x += particles[i].vx; particles[i].y += particles[i].vy; particles[i].life--;
    }

    if (gameState == STATE_REPLAY) {
        if (++replaySubTick >= 5) {
            replaySubTick = 0;
            replayCursor++;
            if (replayCursor >= replayCount) gameState = (roundNumber > WIN_ROUNDS) ? STATE_GAME_OVER : STATE_ROUND_OVER;
        }
    } else if (gameState == STATE_PLAYING) {
        logicAccumMs += 20;
        interpAlpha = (float)logicAccumMs / (float)currentTickMs;
        if (interpAlpha > 1.0f) interpAlpha = 1.0f;

        if (logicAccumMs >= currentTickMs) {
            logicAccumMs = 0; interpAlpha = 0.0f;
            for (int s = 0; s < 3; s++) {
                if (snakes[s].speedTimer > 0) snakes[s].speedTimer--;
                if (snakes[s].ghostTimer > 0) snakes[s].ghostTimer--;
                if (snakes[s].reverseTimer > 0) snakes[s].reverseTimer--;
            }
            if (!starActive) { if (--starTimer <= 0) { SpawnFreeCell(starX, starY); starActive = 1; starTimer = 70; } }
            else if (--starTimer <= 0) { starActive = 0; starTimer = 80; }

            if (!pUpActive && --pUpSpawnTimer <= 0) { SpawnFreeCell(pUpX, pUpY); pUpType = rand() % 4; pUpActive = 1; }

            if (gameMode == 1 || gameMode == 3) ComputeAIMove(snakes[1]);
            if (gameMode == 3) ComputeAIMove(snakes[2]);

            for (int s = 0; s < 3; s++) StepSnake(s);
            RecordReplayFrame();

            // Head-on collisions for all active pairs
            for (int a = 0; a < 3; a++) {
                for (int b = a + 1; b < 3; b++) {
                    if (snakes[a].active && snakes[b].active && snakes[a].alive && snakes[b].alive &&
                        snakes[a].x[0] == snakes[b].x[0] && snakes[a].y[0] == snakes[b].y[0]) {
                        snakes[a].alive = snakes[b].alive = false; shakeFrames = 3;
                    }
                }
            }

            int aliveCount = 0, lastAlive = -1;
            for (int s = 0; s < 3; s++) if (snakes[s].active && snakes[s].alive) { aliveCount++; lastAlive = s; }
            if ((gameMode != 3 && (!snakes[0].alive || !snakes[1].alive)) || (gameMode == 3 && aliveCount <= 1)) {
                if (aliveCount == 1) { snakes[lastAlive].roundsWon++; sprintf(roundMessage, "Round %d: Snake %d Wins!", roundNumber, lastAlive + 1); }
                else sprintf(roundMessage, "Round %d: Head-on! Draw!", roundNumber);

                if (snakes[0].roundsWon >= WIN_ROUNDS || snakes[1].roundsWon >= WIN_ROUNDS || snakes[2].roundsWon >= WIN_ROUNDS) {
                    gameState = STATE_GAME_OVER; PlayVoiceOver("vo_win.wav");
                } else { roundNumber++; gameState = STATE_ROUND_OVER; }
            }

            int maxLen = 4;
            for (int s = 0; s < 3; s++) if (snakes[s].active) {
                if (snakes[s].length > snakes[s].maxLength) snakes[s].maxLength = snakes[s].length;
                if (snakes[s].length > maxLen) maxLen = snakes[s].length;
            }
            currentTickMs = 145 - (maxLen * 3);
            if (currentTickMs < 65) currentTickMs = 65;
            if (snakes[0].speedTimer > 0 || snakes[1].speedTimer > 0 || snakes[2].speedTimer > 0) currentTickMs = (int)(currentTickMs * 0.65f);
        }
    }
    glutPostRedisplay();
    glutTimerFunc(20, OnTimer, 0);
}

void OnKeyPress(unsigned char key, int x, int y) {
    if (key == 27) exit(0);
    if (gameState == STATE_MENU) {
        if (key == '1') gameMode = 1;
        else if (key == '2') gameMode = 2;
        else if (key == 'a' || key == 'A') aiLevel = (aiLevel % 3) + 1;
        else if (key == 'm' || key == 'M') selectedMap = (selectedMap + 1) % 3;
        else if (key == 13 || key == ' ') StartNewMatch();
    } else if (gameState == STATE_PLAYING) {
        if (gameMode == 2) {
            if (key == 'd' || key == 'D') EnqueueDir(snakes[1], 0);
            else if (key == 'w' || key == 'W') EnqueueDir(snakes[1], 1);
            else if (key == 'a' || key == 'A') EnqueueDir(snakes[1], 2);
            else if (key == 's' || key == 'S') EnqueueDir(snakes[1], 3);
        }
        if (key == 'p' || key == 'P') gameState = STATE_PAUSED;
        else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_PAUSED) {
        if (key == 'p' || key == 'P') gameState = STATE_PLAYING;
        else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_ROUND_OVER) {
        if (key == ' ' || key == 13) { InitRound(); gameState = STATE_PLAYING; }
        else if ((key == 'v' || key == 'V') && replayCount > 0) { replayCursor = 0; replaySubTick = 0; gameState = STATE_REPLAY; }
    } else if (gameState == STATE_GAME_OVER) {
        if (key == 'r' || key == 'R') StartNewMatch();
        else if ((key == 'v' || key == 'V') && replayCount > 0) { replayCursor = 0; replaySubTick = 0; gameState = STATE_REPLAY; }
        else if (key == 'm' || key == 'M') gameState = STATE_MENU;
    } else if (gameState == STATE_REPLAY && key == ' ') {
        gameState = STATE_ROUND_OVER;
    }
    glutPostRedisplay();
}

void OnSpecialKeyPress(int key, int x, int y) {
    if (gameState == STATE_PLAYING) {
        if (key == GLUT_KEY_RIGHT) EnqueueDir(snakes[0], 0);
        else if (key == GLUT_KEY_UP) EnqueueDir(snakes[0], 1);
        else if (key == GLUT_KEY_LEFT) EnqueueDir(snakes[0], 2);
        else if (key == GLUT_KEY_DOWN) EnqueueDir(snakes[0], 3);
    }
}

void OnReshape(int w, int h) {
    if (h == 0) h = 1;
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    gluOrtho2D(0.0, GRID_SIZE, 0.0, GRID_SIZE + 3.0);
}

void InitGraphics(int argc, char* argv[]) {
    srand((unsigned int)time(NULL));
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA);
    glutInitWindowPosition(100, 60);
    glutInitWindowSize(720, 780);
    glutCreateWindow("Snake Wars 2D");
    glClearColor(0.08f, 0.10f, 0.17f, 1.0f);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glutDisplayFunc(OnDisplay); glutReshapeFunc(OnReshape);
    glutKeyboardFunc(OnKeyPress); glutSpecialFunc(OnSpecialKeyPress);
    glutTimerFunc(20, OnTimer, 0);
    glutMainLoop();
}

int main(int argc, char* argv[]) { InitGraphics(argc, argv); return 0; }
