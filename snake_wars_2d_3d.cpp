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

enum GameState { STATE_MENU, STATE_PLAYING, STATE_PAUSED, STATE_ROUND_OVER, STATE_GAME_OVER };
GameState gameState = STATE_MENU;

int gameMode = 2;    // 1=1P vs AI, 2=2P, 3=3-Snake FFA
int aiLevel = 3;     // 1=Random Safe, 2=BFS Food, 3=BFS + Flood-Fill
int selectedMap = 0; // 0=Open, 1=Pillars, 2=Gates, 3=Random(Flood-Fill Validated)
int bestScore = 0;
int obstacles[GRID_SIZE][GRID_SIZE];

struct Snake {
    int x[MAX_LEN], z[MAX_LEN];
    int prevX[MAX_LEN], prevZ[MAX_LEN];
    int length, dir, dirQueue[2], queueCount;
    int score, roundsWon, applesEaten, powerUpsUsed, totalApples, totalPowerUps, maxLength;
    int speedTimer, shieldActive, ghostTimer, reverseTimer;
    bool alive, active;
};

Snake snakes[3];
int appleX[2], appleZ[2];
int starX = -1, starZ = -1, starActive = 0, starTimer = 0;
float starAngle = 0.0f;
int portalAX = 4, portalAZ = 15, portalBX = 25, portalBZ = 15;
int pUpX = -1, pUpZ = -1, pUpType = 0, pUpActive = 0, pUpSpawnTimer = 0;
int roundNumber = 1;
char roundMessage[128] = "";

int logicAccumMs = 0, currentTickMs = 135, animFrame = 0;
float interpAlpha = 1.0f;

struct Particle3D { float x, y, z, vx, vy, vz, r, g, b; int life; };
Particle3D particles[MAX_PARTICLES];
int shakeFrames = 0;

void PlayVoiceOver(const char* wavFile) { PlaySoundA(wavFile, NULL, SND_ASYNC | SND_FILENAME | SND_NODEFAULT); }
void PlayOverlapSFX(const char* alias, const char* file) {
    char cmd[256]; sprintf(cmd, "close %s", alias); mciSendStringA(cmd, NULL, 0, NULL);
    sprintf(cmd, "open \"%s\" alias %s", file, alias);
    if (mciSendStringA(cmd, NULL, 0, NULL) == 0) { sprintf(cmd, "play %s from 0", alias); mciSendStringA(cmd, NULL, 0, NULL); }
}

void SpawnParticles3D(float cx, float cy, float cz, float r, float g, float b) {
    for (int i = 0; i < 15; i++) {
        float ang = (2.0f * PI * i) / 15.0f, spd = 0.14f + (rand() % 12) * 0.015f;
        particles[i].x = cx; particles[i].y = cy; particles[i].z = cz;
        particles[i].vx = cosf(ang) * spd; particles[i].vy = 0.14f; particles[i].vz = sinf(ang) * spd;
        particles[i].r = r; particles[i].g = g; particles[i].b = b; particles[i].life = 12;
    }
}

void DrawText(float x, float y, const char* text, void* font = GLUT_BITMAP_HELVETICA_18) {
    glRasterPos2f(x, y);
    for (int i = 0; text[i] != '\0'; i++) glutBitmapCharacter(font, text[i]);
}

bool ValidateMapFloodFill() {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qz[MAX_LEN], head = 0, tail = 0, freeTotal = 0, sx = -1, sz = -1;
    for (int x = 0; x < GRID_SIZE; x++) for (int z = 0; z < GRID_SIZE; z++)
        if (obstacles[x][z] == 0) { freeTotal++; if (sx == -1) { sx = x; sz = z; } }
    if (sx == -1) return false;
    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    vis[sx][sz] = true; qx[tail] = sx; qz[tail] = sz; tail++;
    while (head < tail) {
        int cx = qx[head], cz = qz[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], nz = cz + dz[d];
            if (nx >= 0 && nx < GRID_SIZE && nz >= 0 && nz < GRID_SIZE && !vis[nx][nz] && obstacles[nx][nz] == 0) {
                vis[nx][nz] = true; qx[tail] = nx; qz[tail] = nz; tail++;
            }
        }
    }
    return tail == freeTotal;
}

void BuildMap(int mapId) {
    for (int x = 0; x < GRID_SIZE; x++) for (int z = 0; z < GRID_SIZE; z++) obstacles[x][z] = 0;
    if (mapId == 1) {
        for (int i = 7; i <= 9; i++) for (int j = 7; j <= 9; j++) {
            obstacles[i][j] = obstacles[GRID_SIZE - 1 - i][j] = 1;
            obstacles[i][GRID_SIZE - 1 - j] = obstacles[GRID_SIZE - 1 - i][GRID_SIZE - 1 - j] = 1;
        }
    } else if (mapId == 2) {
        for (int x = 9; x < 21; x++) if (x != 14 && x != 15) obstacles[x][10] = obstacles[x][19] = 1;
    } else if (mapId == 3) {
        for (int k = 0; k < 45; k++) {
            int rx = 2 + rand() % (GRID_SIZE - 4), rz = 2 + rand() % (GRID_SIZE - 4);
            if ((rx < 9 && rz > 22) || (rx > 20 && rz < 7) || (rx < 9 && rz < 7)) continue;
            obstacles[rx][rz] = 1;
            if (!ValidateMapFloodFill()) obstacles[rx][rz] = 0;
        }
    }
}

bool IsCellFree(int cx, int cz) {
    if (cx < 0 || cx >= GRID_SIZE || cz < 0 || cz >= GRID_SIZE) return false;
    if (obstacles[cx][cz] == 1) return false;
    if ((cx == portalAX && cz == portalAZ) || (cx == portalBX && cz == portalBZ)) return false;
    for (int s = 0; s < 3; s++) if (snakes[s].active)
        for (int i = 0; i < snakes[s].length; i++) if (snakes[s].x[i] == cx && snakes[s].z[i] == cz) return false;
    for (int i = 0; i < 2; i++) if (appleX[i] == cx && appleZ[i] == cz) return false;
    if (starActive && starX == cx && starZ == cz) return false;
    if (pUpActive && pUpX == cx && pUpZ == cz) return false;
    return true;
}

void SpawnFreeCell(int &outX, int &outZ) {
    int tries = 0;
    do { outX = rand() % GRID_SIZE; outZ = rand() % GRID_SIZE; tries++; } while (!IsCellFree(outX, outZ) && tries < 500);
}

void ResetSnake(int idx, int sx, int sz, int dir, bool active) {
    Snake &s = snakes[idx];
    s.active = active; s.alive = active; s.length = 4; s.dir = dir; s.queueCount = 0;
    s.applesEaten = s.powerUpsUsed = s.speedTimer = s.shieldActive = s.ghostTimer = s.reverseTimer = 0;
    int dx = (dir == 0) ? -1 : (dir == 2 ? 1 : 0), dz = (dir == 1) ? 1 : (dir == 3 ? -1 : 0);
    for (int i = 0; i < s.length; i++) { s.x[i] = s.prevX[i] = sx + dx * i; s.z[i] = s.prevZ[i] = sz + dz * i; }
}

void InitRound() {
    BuildMap(selectedMap);
    ResetSnake(0, 6, 25, 0, true);
    ResetSnake(1, 23, 4, 2, true);
    ResetSnake(2, 6, 4, 3, gameMode == 3);
    SpawnFreeCell(portalAX, portalAZ); SpawnFreeCell(portalBX, portalBZ);
    appleX[0] = appleZ[0] = appleX[1] = appleZ[1] = -1;
    starActive = 0; starTimer = 60; pUpActive = 0; pUpSpawnTimer = 45;
    shakeFrames = 0; logicAccumMs = 0; interpAlpha = 1.0f;
    for (int i = 0; i < MAX_PARTICLES; i++) particles[i].life = 0;
    SpawnFreeCell(appleX[0], appleZ[0]); SpawnFreeCell(appleX[1], appleZ[1]);
    PlayVoiceOver("vo_round_start.wav"); PlayOverlapSFX("bgm", "bgm.mp3");
}

void StartNewMatch() {
    for (int i = 0; i < 3; i++) {
        snakes[i].score = 0; snakes[i].roundsWon = 0;
        snakes[i].totalApples = 0; snakes[i].totalPowerUps = 0; snakes[i].maxLength = 4;
    }
    roundNumber = 1; InitRound(); gameState = STATE_PLAYING;
}

void EnqueueDir(Snake &s, int newDir) {
    if (s.reverseTimer > 0) newDir = (newDir + 2) % 4;
    int last = (s.queueCount > 0) ? s.dirQueue[s.queueCount - 1] : s.dir;
    if (newDir == last || (newDir + 2) % 4 == last) return;
    if (s.queueCount < 2) s.dirQueue[s.queueCount++] = newDir;
}

bool WillCollide(int nx, int nz, bool isGhost) {
    if (nx < 0 || nx >= GRID_SIZE || nz < 0 || nz >= GRID_SIZE) return true;
    if (obstacles[nx][nz] == 1) return true;
    if (!isGhost) {
        for (int s = 0; s < 3; s++) if (snakes[s].active && snakes[s].alive)
            for (int i = 0; i < snakes[s].length; i++) if (snakes[s].x[i] == nx && snakes[s].z[i] == nz) return true;
    }
    return false;
}

int BFSDistToFood(int sx, int sz, bool isGhost) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qz[MAX_LEN], qd[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    vis[sx][sz] = true; qx[tail] = sx; qz[tail] = sz; qd[tail] = 1; tail++;
    while (head < tail) {
        int cx = qx[head], cz = qz[head], cd = qd[head]; head++;
        if ((cx == appleX[0] && cz == appleZ[0]) || (cx == appleX[1] && cz == appleZ[1]) || (starActive && cx == starX && cz == starZ)) return cd;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], nz = cz + dz[d];
            if (nx >= 0 && nx < GRID_SIZE && nz >= 0 && nz < GRID_SIZE && !vis[nx][nz] && !WillCollide(nx, nz, isGhost)) {
                vis[nx][nz] = true; qx[tail] = nx; qz[tail] = nz; qd[tail] = cd + 1; tail++;
            }
        }
    }
    return 9999;
}

int CountReachableCells(int sx, int sz, bool isGhost) {
    bool vis[GRID_SIZE][GRID_SIZE] = { false };
    int qx[MAX_LEN], qz[MAX_LEN], head = 0, tail = 0;
    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    vis[sx][sz] = true; qx[tail] = sx; qz[tail] = sz; tail++;
    while (head < tail && tail < 120) {
        int cx = qx[head], cz = qz[head]; head++;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], nz = cz + dz[d];
            if (nx >= 0 && nx < GRID_SIZE && nz >= 0 && nz < GRID_SIZE && !vis[nx][nz] && !WillCollide(nx, nz, isGhost)) {
                vis[nx][nz] = true; qx[tail] = nx; qz[tail] = nz; tail++;
            }
        }
    }
    return tail;
}

void ComputeAIMove(Snake &ai) {
    if (!ai.active || !ai.alive) return;
    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    int safeDirs[4], safeCount = 0;
    bool ghost = ai.ghostTimer > 0;
    for (int d = 0; d < 4; d++) {
        if ((d + 2) % 4 == ai.dir) continue;
        if (!WillCollide(ai.x[0] + dx[d], ai.z[0] + dz[d], ghost)) safeDirs[safeCount++] = d;
    }
    if (safeCount == 0) return;
    if (aiLevel == 1) { ai.dir = safeDirs[rand() % safeCount]; return; }

    int bestDir = safeDirs[0], bestRank = 999999;
    for (int i = 0; i < safeCount; i++) {
        int d = safeDirs[i], nx = ai.x[0] + dx[d], nz = ai.z[0] + dz[d];
        int bfsDist = BFSDistToFood(nx, nz, ghost);
        int penalty = (aiLevel == 3) ? ((CountReachableCells(nx, nz, ghost) < ai.length + 4) ? 2000 : 0) : 0;
        if (bfsDist + penalty < bestRank) { bestRank = bfsDist + penalty; bestDir = d; }
    }
    ai.dir = bestDir;
}

void StepSnake(int idx) {
    Snake &s = snakes[idx];
    if (!s.active || !s.alive) return;
    if (s.queueCount > 0) { s.dir = s.dirQueue[0]; s.dirQueue[0] = s.dirQueue[1]; s.queueCount--; }
    for (int i = 0; i < s.length; i++) { s.prevX[i] = s.x[i]; s.prevZ[i] = s.z[i]; }

    int dx[4] = { 1, 0, -1, 0 }, dz[4] = { 0, -1, 0, 1 };
    int nx = s.x[0] + dx[s.dir], nz = s.z[0] + dz[s.dir];

    if (nx == portalAX && nz == portalAZ) { nx = portalBX; nz = portalBZ; SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 0.2f, 0.9f, 1.0f); }
    else if (nx == portalBX && nz == portalBZ) { nx = portalAX; nz = portalAZ; SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 0.9f, 0.3f, 1.0f); }

    if (WillCollide(nx, nz, s.ghostTimer > 0)) {
        if (s.shieldActive) {
            s.shieldActive = 0; shakeFrames = 3;
            bool escaped = false;
            for (int d = 0; d < 4; d++) {
                if ((d + 2) % 4 == s.dir) continue;
                int tx = s.x[0] + dx[d], tz = s.z[0] + dz[d];
                if (!WillCollide(tx, tz, false)) { s.dir = d; nx = tx; nz = tz; escaped = true; break; }
            }
            if (!escaped) { s.alive = false; return; }
        } else { s.alive = false; shakeFrames = 3; return; }
    }

    for (int i = s.length; i > 0; i--) { s.x[i] = s.x[i - 1]; s.z[i] = s.z[i - 1]; }
    s.x[0] = nx; s.z[0] = nz;

    for (int i = 0; i < 2; i++) {
        if (nx == appleX[i] && nz == appleZ[i]) {
            if (s.length < MAX_LEN - 1) { s.prevX[s.length] = s.x[s.length - 1]; s.prevZ[s.length] = s.z[s.length - 1]; s.length++; }
            s.score += 1; s.applesEaten++; s.totalApples++; if (s.score > bestScore) bestScore = s.score;
            SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 1.0f, 0.25f, 0.25f);
            PlayOverlapSFX("eat", "eat.wav"); SpawnFreeCell(appleX[i], appleZ[i]);
        }
    }

    if (starActive && nx == starX && nz == starZ) {
        int grow = 3;
        while (grow-- > 0 && s.length < MAX_LEN - 1) {
            s.x[s.length] = s.prevX[s.length] = s.x[s.length - 1];
            s.z[s.length] = s.prevZ[s.length] = s.z[s.length - 1]; s.length++;
        }
        s.score += 3; if (s.score > bestScore) bestScore = s.score;
        SpawnParticles3D(nx + 0.5f, 0.6f, nz + 0.5f, 1.0f, 0.85f, 0.1f);
        PlayVoiceOver("vo_star.wav"); starActive = 0; starTimer = 80;
    }

    if (pUpActive && nx == pUpX && nz == pUpZ) {
        s.powerUpsUsed++; s.totalPowerUps++; SpawnParticles3D(nx + 0.5f, 0.5f, nz + 0.5f, 0.2f, 0.9f, 1.0f);
        if (pUpType == 0) { s.speedTimer = 45; PlayVoiceOver("vo_speed.wav"); }
        else if (pUpType == 1) { s.shieldActive = 1; PlayVoiceOver("vo_shield.wav"); }
        else if (pUpType == 2) { s.ghostTimer = 25; }
        else {
            for (int k = 0; k < 3; k++) if (k != idx && snakes[k].active) snakes[k].reverseTimer = 40;
            PlayVoiceOver("vo_reverse.wav");
        }
        pUpActive = 0; pUpSpawnTimer = 60;
    }
}

void DrawSnake3D(Snake &s, float r, float g, float b) {
    if (!s.active) return;
    float alpha = (gameState == STATE_PLAYING) ? interpAlpha : 1.0f;
    for (int i = 0; i < s.length; i++) {
        bool portalJump = (abs(s.x[i] - s.prevX[i]) > 1 || abs(s.z[i] - s.prevZ[i]) > 1);
        float ix = portalJump ? (float)s.x[i] : s.prevX[i] + (s.x[i] - s.prevX[i]) * alpha;
        float iz = portalJump ? (float)s.z[i] : s.prevZ[i] + (s.z[i] - s.prevZ[i]) * alpha;
        float shade = (i == 0) ? 1.0f : (0.92f - 0.32f * ((float)i / (s.length + 1)));
        glPushMatrix();
        glTranslatef(ix + 0.5f, 0.48f, iz + 0.5f);
        glColor4f(r * shade, g * shade, b * shade, s.ghostTimer > 0 ? 0.5f : 1.0f);
        glutSolidCube(i == 0 ? 0.92 : 0.82);
        if (i == 0 && s.shieldActive) { glColor3f(1, 1, 1); glutWireCube(1.18); }
        if (i == 0) {
            float dx[4] = { 0.35f, 0, -0.35f, 0 }, dz[4] = { 0, -0.35f, 0, 0.35f };
            float px = -dz[s.dir], pz = dx[s.dir];
            for (int e = -1; e <= 1; e += 2) {
                glPushMatrix();
                glTranslatef(dx[s.dir] * 0.6f + px * 0.6f * e, 0.38f, dz[s.dir] * 0.6f + pz * 0.6f * e);
                glColor3f(1, s.alive ? 1.0f : 0.1f, s.alive ? 1.0f : 0.1f);
                glutSolidSphere(0.13, 10, 10);
                glPopMatrix();
            }
            if (s.alive && (animFrame / 8) % 2 == 0) {
                glPushMatrix();
                glTranslatef(dx[s.dir] * 1.6f, -0.05f, dz[s.dir] * 1.6f);
                glColor3f(1.0f, 0.15f, 0.2f);
                glScalef(dx[s.dir] != 0 ? 0.45f : 0.12f, 0.08f, dz[s.dir] != 0 ? 0.45f : 0.12f);
                glutSolidCube(1.0);
                glPopMatrix();
            }
        }
        glPopMatrix();
    }
}

void Draw2DOverlay() {
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); gluOrtho2D(0, 100, 0, 100);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();

    glColor4f(0.06f, 0.08f, 0.14f, 0.92f);
    glBegin(GL_QUADS); glVertex2f(0, 93); glVertex2f(100, 93); glVertex2f(100, 100); glVertex2f(0, 100); glEnd();

    char hud[160];
    glColor3f(0.3f, 0.95f, 0.4f);
    sprintf(hud, "P1:%d R:%d/5 %s%s%s", snakes[0].score, snakes[0].roundsWon,
            snakes[0].shieldActive ? "[SHD]" : "", snakes[0].ghostTimer > 0 ? "[GH]" : "", snakes[0].speedTimer > 0 ? "[SPD]" : "");
    DrawText(2, 95.5f, hud, GLUT_BITMAP_HELVETICA_12);
    glColor3f(0.4f, 0.7f, 1.0f);
    sprintf(hud, "P2:%d R:%d/5 %s", snakes[1].score, snakes[1].roundsWon, snakes[1].reverseTimer > 0 ? "[REV]" : "");
    DrawText(36, 95.5f, hud, GLUT_BITMAP_HELVETICA_12);
    glColor3f(1.0f, 0.85f, 0.25f);
    sprintf(hud, gameMode == 3 ? "P3:%d R:%d/5 | Best:%d" : "Rnd:%d | Best:%d",
            gameMode == 3 ? snakes[2].score : roundNumber, gameMode == 3 ? snakes[2].roundsWon : bestScore, bestScore);
    DrawText(68, 95.5f, hud, GLUT_BITMAP_HELVETICA_12);

    if (gameState != STATE_PLAYING) {
        glColor4f(0.05f, 0.06f, 0.12f, 0.95f);
        glBegin(GL_QUADS); glVertex2f(12, 16); glVertex2f(88, 16); glVertex2f(88, 84); glVertex2f(12, 84); glEnd();
        glColor3f(0.25f, 0.72f, 0.95f);
        glBegin(GL_LINE_LOOP); glVertex2f(12, 16); glVertex2f(88, 16); glVertex2f(88, 84); glVertex2f(12, 84); glEnd();

        char line[160];
        if (gameState == STATE_MENU) {
            glColor3f(1, 0.85f, 0.2f); DrawText(33, 73, "SNAKE WARS (3D BONUS)");
            glColor3f(1, 1, 1);
            sprintf(line, "Mode [1/2/3]: %s", gameMode == 1 ? "1P vs AI" : (gameMode == 2 ? "2P (Arrows vs WASD)" : "3-Snake FFA (1 Human + 2 AI)"));
            DrawText(20, 60, line);
            sprintf(line, "AI [A]: L%d | Map [M]: #%d", aiLevel, selectedMap + 1);
            DrawText(20, 50, line);
            glColor3f(0.75f, 0.82f, 0.95f);
            DrawText(20, 38, "Controls: Arrows/WASD | P=Pause | R=Restart", GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f); DrawText(28, 25, "Press ENTER or SPACE to Start");
        } else if (gameState == STATE_PAUSED) {
            glColor3f(1, 0.85f, 0.2f); DrawText(44, 55, "PAUSED");
            glColor3f(1, 1, 1); DrawText(30, 44, "Press P to Resume or R to Restart", GLUT_BITMAP_HELVETICA_12);
        } else if (gameState == STATE_ROUND_OVER) {
            glColor3f(1, 0.85f, 0.2f); DrawText(28, 70, roundMessage);
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1 -> Len:%d  Apples:%d  PowerUps:%d", snakes[0].length, snakes[0].applesEaten, snakes[0].powerUpsUsed);
            DrawText(22, 58, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2 -> Len:%d  Apples:%d  PowerUps:%d", snakes[1].length, snakes[1].applesEaten, snakes[1].powerUpsUsed);
            DrawText(22, 49, line, GLUT_BITMAP_HELVETICA_12);
            if (gameMode == 3) {
                glColor3f(1.0f, 0.6f, 0.15f);
                sprintf(line, "P3 -> Len:%d  Apples:%d  PowerUps:%d", snakes[2].length, snakes[2].applesEaten, snakes[2].powerUpsUsed);
                DrawText(22, 40, line, GLUT_BITMAP_HELVETICA_12);
            }
            glColor3f(1, 1, 1); DrawText(32, 26, "Press SPACE for Next Round");
        } else if (gameState == STATE_GAME_OVER) {
            int winIdx = 0;
            for (int i = 1; i < 3; i++) if (snakes[i].active && snakes[i].roundsWon > snakes[winIdx].roundsWon) winIdx = i;
            glColor3f(1, 0.85f, 0.2f);
            sprintf(line, "MATCH COMPLETE! SNAKE %d WINS!", winIdx + 1);
            DrawText(24, 72, line);
            glColor3f(0.3f, 0.95f, 0.4f);
            sprintf(line, "P1: R:%d | Len:%d(Max:%d) | Apples:%d | Pwr:%d | Score:%d",
                    snakes[0].roundsWon, snakes[0].length, snakes[0].maxLength, snakes[0].totalApples, snakes[0].totalPowerUps, snakes[0].score);
            DrawText(16, 60, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.4f, 0.7f, 1.0f);
            sprintf(line, "P2: R:%d | Len:%d(Max:%d) | Apples:%d | Pwr:%d | Score:%d",
                    snakes[1].roundsWon, snakes[1].length, snakes[1].maxLength, snakes[1].totalApples, snakes[1].totalPowerUps, snakes[1].score);
            DrawText(16, 51, line, GLUT_BITMAP_HELVETICA_12);
            if (gameMode == 3) {
                glColor3f(1.0f, 0.6f, 0.15f);
                sprintf(line, "P3: R:%d | Len:%d(Max:%d) | Apples:%d | Pwr:%d | Score:%d",
                        snakes[2].roundsWon, snakes[2].length, snakes[2].maxLength, snakes[2].totalApples, snakes[2].totalPowerUps, snakes[2].score);
                DrawText(16, 42, line, GLUT_BITMAP_HELVETICA_12);
            }
            glColor3f(1, 1, 1);
            sprintf(line, "Best Score: %d", bestScore);
            DrawText(38, 33, line, GLUT_BITMAP_HELVETICA_12);
            glColor3f(0.3f, 0.95f, 0.4f); DrawText(28, 22, "Press R for Rematch or M for Menu");
        }
    }

    glPopMatrix(); glMatrixMode(GL_PROJECTION); glPopMatrix(); glMatrixMode(GL_MODELVIEW);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
}

void OnDisplay() {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    gluLookAt(15.0, 28.0, 36.0, 15.0, 0.0, 15.0, 0.0, 1.0, 0.0);
    if (shakeFrames > 0 && gameState == STATE_PLAYING)
        glTranslatef(((rand() % 11) - 5) * 0.12f, 0, ((rand() % 11) - 5) * 0.12f);

    GLfloat lightPos[] = { 15.0f, 32.0f, 20.0f, 1.0f };
    glLightfv(GL_LIGHT0, GL_POSITION, lightPos);

    // 3D Floor + Grid Lines
    glDisable(GL_LIGHTING);
    glColor3f(0.10f, 0.12f, 0.20f);
    glBegin(GL_QUADS); glVertex3f(0, 0, 0); glVertex3f(GRID_SIZE, 0, 0); glVertex3f(GRID_SIZE, 0, GRID_SIZE); glVertex3f(0, 0, GRID_SIZE); glEnd();
    glColor3f(0.17f, 0.20f, 0.32f);
    glBegin(GL_LINES);
    for (int i = 0; i <= GRID_SIZE; i++) {
        glVertex3f((float)i, 0.02f, 0); glVertex3f((float)i, 0.02f, GRID_SIZE);
        glVertex3f(0, 0.02f, (float)i); glVertex3f(GRID_SIZE, 0.02f, (float)i);
    }
    glEnd();
    glEnable(GL_LIGHTING);

    if (gameState != STATE_MENU) {
        glColor3f(0.45f, 0.48f, 0.6f);
        for (int x = 0; x < GRID_SIZE; x++) for (int z = 0; z < GRID_SIZE; z++) if (obstacles[x][z]) {
            glPushMatrix(); glTranslatef(x + 0.5f, 0.5f, z + 0.5f); glutSolidCube(0.95); glPopMatrix();
        }

        glColor3f(0.1f, 0.9f, 1.0f); glPushMatrix(); glTranslatef(portalAX + 0.5f, 0.3f, portalAZ + 0.5f); glutSolidTorus(0.12, 0.35, 8, 14); glPopMatrix();
        glColor3f(0.9f, 0.2f, 1.0f); glPushMatrix(); glTranslatef(portalBX + 0.5f, 0.3f, portalBZ + 0.5f); glutSolidTorus(0.12, 0.35, 8, 14); glPopMatrix();

        glColor3f(0.95f, 0.2f, 0.2f);
        for (int i = 0; i < 2; i++) if (appleX[i] >= 0) {
            glPushMatrix(); glTranslatef(appleX[i] + 0.5f, 0.45f, appleZ[i] + 0.5f); glutSolidSphere(0.4, 14, 14); glPopMatrix();
        }

        if (starActive) {
            glPushMatrix(); glTranslatef(starX + 0.5f, 0.6f, starZ + 0.5f); glRotatef(starAngle, 0, 1, 0);
            glColor3f(1, 0.85f, 0.1f); glutSolidOctahedron(); glPopMatrix();
        }

        if (pUpActive) {
            glPushMatrix(); glTranslatef(pUpX + 0.5f, 0.5f, pUpZ + 0.5f); glRotatef(starAngle, 0, 1, 0);
            glColor3f(0.2f, 0.9f, 1.0f); glutSolidTorus(0.15, 0.32, 10, 16); glPopMatrix();
        }

        DrawSnake3D(snakes[0], 0.2f, 0.88f, 0.35f);
        DrawSnake3D(snakes[1], 0.25f, 0.55f, 0.98f);
        DrawSnake3D(snakes[2], 1.0f, 0.6f, 0.15f);

        glDisable(GL_LIGHTING);
        glPointSize(5.0f); glBegin(GL_POINTS);
        for (int i = 0; i < MAX_PARTICLES; i++) if (particles[i].life > 0) {
            glColor3f(particles[i].r, particles[i].g, particles[i].b);
            glVertex3f(particles[i].x, particles[i].y, particles[i].z);
        }
        glEnd(); glPointSize(1.0f);
        glEnable(GL_LIGHTING);
    }

    Draw2DOverlay();
    glutSwapBuffers();
}

void OnTimer(int value) {
    animFrame++;
    starAngle += 5.0f; if (starAngle >= 360.0f) starAngle -= 360.0f;
    if (shakeFrames > 0) shakeFrames--;
    for (int i = 0; i < MAX_PARTICLES; i++) if (particles[i].life > 0) {
        particles[i].x += particles[i].vx; particles[i].y += particles[i].vy; particles[i].z += particles[i].vz; particles[i].life--;
    }

    if (gameState == STATE_PLAYING) {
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
            if (!starActive) { if (--starTimer <= 0) { SpawnFreeCell(starX, starZ); starActive = 1; starTimer = 70; } }
            else if (--starTimer <= 0) { starActive = 0; starTimer = 80; }
            if (!pUpActive && --pUpSpawnTimer <= 0) { SpawnFreeCell(pUpX, pUpZ); pUpType = rand() % 4; pUpActive = 1; }

            if (gameMode == 1 || gameMode == 3) ComputeAIMove(snakes[1]);
            if (gameMode == 3) ComputeAIMove(snakes[2]);
            for (int s = 0; s < 3; s++) StepSnake(s);

            for (int a = 0; a < 3; a++) {
                for (int b = a + 1; b < 3; b++) {
                    if (snakes[a].active && snakes[b].active && snakes[a].alive && snakes[b].alive &&
                        snakes[a].x[0] == snakes[b].x[0] && snakes[a].z[0] == snakes[b].z[0]) {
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
            currentTickMs = 145 - (maxLen * 3); if (currentTickMs < 65) currentTickMs = 65;
            if (snakes[0].speedTimer > 0 || snakes[1].speedTimer > 0 || snakes[2].speedTimer > 0) currentTickMs = (int)(currentTickMs * 0.65f);
        }
    }
    glutPostRedisplay();
    glutTimerFunc(20, OnTimer, 0);
}

void OnKeyPress(unsigned char key, int x, int y) {
    if (key == 27) exit(0);
    if (gameState == STATE_MENU) {
        if (key == '1') gameMode = 1; else if (key == '2') gameMode = 2; else if (key == '3') gameMode = 3;
        else if (key == 'a' || key == 'A') aiLevel = (aiLevel % 3) + 1;
        else if (key == 'm' || key == 'M') selectedMap = (selectedMap + 1) % 4;
        else if (key == 13 || key == ' ') StartNewMatch();
    } else if (gameState == STATE_PLAYING) {
        if (gameMode == 2) {
            if (key == 'd' || key == 'D') EnqueueDir(snakes[1], 0); else if (key == 'w' || key == 'W') EnqueueDir(snakes[1], 1);
            else if (key == 'a' || key == 'A') EnqueueDir(snakes[1], 2); else if (key == 's' || key == 'S') EnqueueDir(snakes[1], 3);
        }
        if (key == 'p' || key == 'P') gameState = STATE_PAUSED; else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_PAUSED) {
        if (key == 'p' || key == 'P') gameState = STATE_PLAYING; else if (key == 'r' || key == 'R') StartNewMatch();
    } else if (gameState == STATE_ROUND_OVER) {
        if (key == ' ' || key == 13) { InitRound(); gameState = STATE_PLAYING; }
    } else if (gameState == STATE_GAME_OVER) {
        if (key == 'r' || key == 'R') StartNewMatch(); else if (key == 'm' || key == 'M') gameState = STATE_MENU;
    }
    glutPostRedisplay();
}

void OnSpecialKeyPress(int key, int x, int y) {
    if (gameState == STATE_PLAYING) {
        if (key == GLUT_KEY_RIGHT) EnqueueDir(snakes[0], 0); else if (key == GLUT_KEY_UP) EnqueueDir(snakes[0], 1);
        else if (key == GLUT_KEY_LEFT) EnqueueDir(snakes[0], 2); else if (key == GLUT_KEY_DOWN) EnqueueDir(snakes[0], 3);
    }
}

void OnReshape(int w, int h) {
    if (h == 0) h = 1;
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    gluPerspective(48.0, (double)w / (double)h, 1.0, 120.0);
}

void InitGraphics(int argc, char* argv[]) {
    srand((unsigned int)time(NULL));
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA | GLUT_DEPTH);
    glutInitWindowPosition(100, 60); glutInitWindowSize(800, 800);
    glutCreateWindow("Snake Wars 3D (Bonus)");
    glClearColor(0.08f, 0.10f, 0.17f, 1.0f);
    glEnable(GL_DEPTH_TEST); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glEnable(GL_COLOR_MATERIAL);
    GLfloat amb[] = { 0.35f, 0.35f, 0.38f, 1.0f };
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    glutDisplayFunc(OnDisplay); glutReshapeFunc(OnReshape);
    glutKeyboardFunc(OnKeyPress); glutSpecialFunc(OnSpecialKeyPress);
    glutTimerFunc(20, OnTimer, 0);
    glutMainLoop();
}

int main(int argc, char* argv[]) { InitGraphics(argc, argv); return 0; }
