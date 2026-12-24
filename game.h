// Downhill MTB - portable game logic and rendering (320x170 RGB565)
#pragma once
#include <stdint.h>
#include <math.h>
#include <stdio.h>

#define SW 320
#define SH 170
#define STEP 4.0f          // terrain sample spacing (px)
#define NS 256             // terrain ring buffer size
#define NOBJ 16

// Suspension tuning (pixels, seconds)
#define SUS_TRAVEL 10.0f   // full travel
#define SUS_SAG     2.5f   // how far it sits under rider weight
#define SUS_K     400.0f   // spring: higher = stiffer
#define SUS_D      18.0f   // damping: lower = bouncier

enum State { TITLE, PLAY, CRASH };
enum Sfx { S_NONE, S_HOP, S_COIN, S_FLIP, S_CRASH };
struct Input { bool pedal; bool hop; bool press; int lean; };   // lean: + = lean back
struct Obj { float x, y; int type; bool live; };                // 1 rock, 2 coin

// One end of the bike. The wheel sticks to the ground, the frame is a mass on a spring.
struct Susp {
  float b, bv, w, travel;                     // frame height, frame speed, wheel height, compression
  void airborne(float wheelY, float vy, float dt) {
    w = wheelY; b = wheelY; bv = vy;
    travel -= travel * fminf(1, 14 * dt);     // extends in the air
  }
  // returns how hard it hit the bottom-out stop (0 = it did not)
  float ride(float wheelY, float dt) {
    float wv = (wheelY - w) / dt, w0 = w, hit = 0;
    for (int i = 1; i <= 4; i++) {
      float h = dt / 4, wi = w0 + wv * h * i;
      bv += (SUS_K * (wi - b) + SUS_D * (wv - bv)) * h;
      b += bv * h;
      float c = SUS_SAG + wi - b;
      if (c > SUS_TRAVEL) { hit = fmaxf(hit, wv - bv); b = wi + SUS_SAG - SUS_TRAVEL; bv = wv; c = SUS_TRAVEL; }
      if (c < 0) { b = wi + SUS_SAG; bv = wv; c = 0; }
      travel = c;
    }
    w = wheelY;
    return hit;
  }
};

struct Game {
  State state = TITLE;
  float x, y, vx, vy, ang, av, camY, spin, wheel, t, air;
  bool ground;
  Susp rear, front; float rough[NS];
  int coins, flips, bonus, best = 0, sfx = S_NONE;
  float msgT; char msg[24];
  float h[NS]; long gen, lastRock; float gy; uint32_t rng;
  int seg, lastSeg, segLen, segI; float segA;
  Obj obj[NOBJ]; int nextObj;

  int rnd(int n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }

  void addObj(float ox, float oy, int type) {
    obj[nextObj] = {ox, oy, type, true};
    nextObj = (nextObj + 1) % NOBJ;
  }

  // Trail generator: one sample at a time (y is up)
  void genSample() {
    if (segI >= segLen) {
      segI = 0;
      int prev = seg; lastSeg = seg;
      seg = gen < 150 ? 0 : rnd(5);          // easy start
      if (seg == 2 && prev == 2) seg = 3;
      segLen = seg == 2 ? 34 : 30 + rnd(30);
      segA = 4 + rnd(8);
    }
    float u = (float)segI / segLen, d = -0.45f;      // gentle descent
    if (seg == 1) d += cosf(u * 6.2832f * 2) * segA * 0.22f;            // rollers
    else if (seg == 2) {                                                // kicker jump
      if (segI < 9) d = 0.3f + segI * 0.22f;
      else if (segI < 14) d = -3.2f;
      else d = -1.1f;
    } else if (seg == 3) d = -0.45f - sinf(u * 3.1416f) * 1.9f;         // steep drop
    gy += d;
    // roots: small bumps the suspension soaks up
    rough[gen % NS] = (seg == 4 && segI > 2 && segI < segLen - 2) ? (segI % 4 < 2 ? 3.0f : 0.0f) : 0.0f;
    float wx = gen * STEP;
    h[gen % NS] = gy;
    if (gen > 120 && seg == 0 && lastSeg != 2 && lastSeg != 3 && segI == segLen / 2 && gen - lastRock > 100) { addObj(wx, gy, 1); lastRock = gen; }
    if (seg == 2 && segI >= 11 && segI <= 19 && segI % 4 == 3) addObj(wx, gy + 40, 2);
    if (seg != 2 && gen > 40 && segI % 14 == 5) addObj(wx, gy + 16, 2);
    gen++; segI++;
  }

  float ground_at(float wx) {
    if (wx < 0) wx = 0;
    long i = (long)(wx / STEP);
    float f = wx / STEP - i;
    return h[i % NS] * (1 - f) + h[(i + 1) % NS] * f;
  }
  float bump_at(float wx) {
    long i = (long)(wx / STEP);
    float f = wx / STEP - i;
    return rough[i % NS] * (1 - f) + rough[(i + 1) % NS] * f;
  }
  float wheelGround(float wx) { return ground_at(wx) + bump_at(wx); }
  float slope_at(float wx) { return atan2f(ground_at(wx + 9) - ground_at(wx - 9), 18); }

  void reset(uint32_t seed) {
    rng = seed ? seed : 1; gen = 0; lastRock = 0; gy = 0; seg = lastSeg = 0; segI = 0; segLen = 50; nextObj = 0;
    for (auto &o : obj) o.live = false;
    while (gen < 200) genSample();
    x = 120; y = ground_at(x); vx = 70; vy = 0; ang = slope_at(x); av = 0;
    camY = y; spin = wheel = t = air = 0; ground = true;
    coins = flips = bonus = 0; msgT = 0; sfx = S_NONE;
    rear = {wheelGround(x - 12), 0, wheelGround(x - 12), SUS_SAG};
    front = {wheelGround(x + 12), 0, wheelGround(x + 12), SUS_SAG};
    rear.bv = front.bv = vx * tanf(ang);
  }

  int meters() { return (int)((x - 120) / 20); }
  int score() { return meters() + coins * 10 + bonus; }

  void crash() {
    state = CRASH; t = 0; sfx = S_CRASH;
    if (score() > best) best = score();
  }

  void update(float dt, const Input &in) {
    t += dt;
    if (state == TITLE) { if (in.press && t > 0.3f) { reset(rng + (uint32_t)(t * 1000)); state = PLAY; } return; }
    if (state == CRASH) { if (in.press && t > 0.8f) { reset(rng + (uint32_t)(t * 1000)); state = PLAY; } return; }
    if (msgT > 0) msgT -= dt;

    while (gen * STEP < x + 500) genSample();

    if (ground) {
      float s = slope_at(x);
      vx += (-420 * sinf(s) + (in.pedal ? 100 : 0) - 0.7f * vx) * dt;
      if (vx < 25) vx = 25;                   // never stall
      if (vx > 210) vx = 210;
      float nx = x + vx * cosf(s) * dt;
      float svy = (ground_at(x + 4) - ground_at(x)) / 4 * vx * cosf(s);
      if (in.hop) { ground = false; vy = fmaxf(svy, 0) + 120; y += 1; av = 0.6f; sfx = S_HOP; air = spin = 0; }
      else {
        float fly = y + svy * dt - 200 * dt * dt;
        if (fly > ground_at(nx) + 0.6f) { ground = false; vy = svy; y = fly; av = 0; air = spin = 0; }
        else {
          y = ground_at(nx);
          float target = slope_at(nx) + (in.lean > 0 ? 0.35f : 0);   // manual
          ang += (target - ang) * fminf(1, 14 * dt);
        }
      }
      x = nx;
    } else {
      air += dt;
      vy -= 300 * dt;
      x += vx * dt; y += vy * dt;
      av += in.lean * 2.2f;
      av *= powf(0.25f, dt);
      if (av > 9) av = 9;
      if (av < -9) av = -9;
      float before = ang;
      ang += av * dt;
      spin += ang - before;
      if (fabsf(av) < 1.5f && fabsf(spin) < 1.5f) {        // mild auto-level
        float want = atan2f(vy, vx) * 0.6f;
        ang += (want - ang) * fminf(1, 2.0f * dt);
      }
      if (y <= ground_at(x)) {
        y = ground_at(x);
        float s = slope_at(x), diff = remainderf(ang - s, 6.28318f);
        if (fabsf(diff) > 1.0f) { crash(); return; }
        ground = true; ang = s; av = 0;
        rear.w = wheelGround(x - 12); front.w = wheelGround(x + 12);
        rear.b = rear.w + SUS_SAG; front.b = front.w + SUS_SAG;      // touchdown from full extension
        rear.bv = vy - fmaxf(diff, 0) * 90;
        front.bv = vy - fmaxf(-diff, 0) * 90;
        int n = (int)((fabsf(spin) + 1.2f) / 6.28318f);
        if (n > 0) {
          flips += n; bonus += 100 * n; sfx = S_FLIP; msgT = 1.5f;
          snprintf(msg, sizeof msg, "%s +%d", spin > 0 ? "BACKFLIP" : "FRONTFLIP", 100 * n);
        } else if (air > 0.7f) {
          int p = (int)(air * 20); bonus += p; msgT = 1.0f;
          snprintf(msg, sizeof msg, "BIG AIR +%d", p);
        }
      }
    }

    if (ground) {
      float hit = rear.ride(wheelGround(x - 12), dt);
      hit = fmaxf(hit, front.ride(wheelGround(x + 12), dt));
      if (hit > 60) {                               // slammed through all the travel
        vx *= 0.75f; msgT = 1.0f; snprintf(msg, sizeof msg, "BOTTOMED OUT");
      }
    } else {
      rear.airborne(y - 12 * sinf(ang), vy, dt);
      front.airborne(y + 12 * sinf(ang), vy, dt);
    }

    wheel += vx * dt / 7;
    for (auto &o : obj) {
      if (!o.live) continue;
      if (o.type == 1 && fabsf(o.x - x) < 8 && y - o.y < 6) { crash(); return; }
      if (o.type == 2 && fabsf(o.x - x) < 14 && fabsf(o.y - (y + 14)) < 20) { o.live = false; coins++; sfx = S_COIN; }
    }
    camY += (y - camY) * fminf(1, 6 * dt);
  }
};

// ---------- drawing ----------
static inline uint16_t rgb(int r, int g, int b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

struct Gfx {
  uint16_t *fb;
  void rect(int x, int y, int w, int h, uint16_t c) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < SH; j++)
      for (int i = x < 0 ? 0 : x; i < x + w && i < SW; i++) fb[j * SW + i] = c;
  }
  void disc(int cx, int cy, int r, uint16_t c) {
    for (int j = -r; j <= r; j++) { int w = (int)sqrtf((float)(r * r - j * j)); rect(cx - w, cy + j, 2 * w + 1, 1, c); }
  }
  void ring(float cx, float cy, float r, uint16_t c) {
    for (int i = 0; i < 40; i++) { float a = i * 0.15708f; rect((int)lroundf(cx + cosf(a) * r), (int)lroundf(cy + sinf(a) * r), 2, 2, c); }
  }
  void line(float x0, float y0, float x1, float y1, uint16_t c, int w = 2) {
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)fmaxf(fabsf(dx), fabsf(dy)) + 1;
    for (int i = 0; i <= n; i++) rect((int)lroundf(x0 + dx * i / n), (int)lroundf(y0 + dy * i / n), w, w, c);
  }
  // 3x5 font, rows top to bottom
  void text(int x, int y, const char *s, int sc, uint16_t c) {
    static const uint16_t AZ[26] = {0x2BED,0x6BAE,0x3923,0x6B6E,0x79A7,0x79A4,0x396B,0x5BED,0x7497,0x126A,0x5BAD,0x4927,0x5FED,
                                    0x6B6D,0x2B6A,0x6BA4,0x2B73,0x6BAD,0x388E,0x7492,0x5B6F,0x5B6A,0x5BFD,0x5AAD,0x5A92,0x72A7};
    static const uint16_t NUM[10] = {0x7B6F,0x2C97,0x73E7,0x72CF,0x5BC9,0x79CF,0x79EF,0x7292,0x7BEF,0x7BCF};
    for (; *s; s++, x += 4 * sc) {
      uint16_t g = 0;
      if (*s == 'W') {                          // W needs 5 columns
        static const uint8_t W5[5] = {0x11, 0x11, 0x15, 0x1B, 0x11};
        for (int j = 0; j < 5; j++)
          for (int i = 0; i < 5; i++) if (W5[j] & (16 >> i)) rect(x + i * sc, y + j * sc, sc, sc, c);
        x += 2 * sc; continue;
      }
      if (*s >= 'A' && *s <= 'Z') g = AZ[*s - 'A'];
      else if (*s >= '0' && *s <= '9') g = NUM[*s - '0'];
      else if (*s == '+') g = 0x05D0;
      else if (*s == '-') g = 0x01C0;
      else if (*s == ':') g = 0x0410;
      for (int i = 0; i < 15; i++) if (g & (0x4000 >> i)) rect(x + (i % 3) * sc, y + (i / 3) * sc, sc, sc, c);
    }
  }
  void center(int y, const char *s, int sc, uint16_t c) {
    int n = 0; for (const char *p = s; *p; p++) n += *p == 'W' ? 6 : 4;
    int x = (SW - (n - 1) * sc) / 2;
    text(x + sc / 2 + 1, y + sc / 2 + 1, s, sc, 0); text(x, y, s, sc, c);
  }
};

static void render(Game &G, uint16_t *fb) {
  Gfx g{fb};
  const float BX = 90, BY = 92;                 // bike screen position
  float camX = G.x - BX;
  auto SY = [&](float wy) { return BY - (wy - G.camY); };

  for (int j = 0; j < SH; j++) g.rect(0, j, SW, 1, rgb(90 + j * 150 / SH, 160 + j * 70 / SH, 235));
  g.disc(270, 30, 14, rgb(255, 230, 120));
  for (int i = 0; i < SW; i++) {                // parallax mountains
    float a = i + camX * 0.12f, b = i + camX * 0.3f;
    int far = (int)(72 + 20 * sinf(a * 0.021f) + 11 * sinf(a * 0.057f));
    int near = (int)(108 + 12 * sinf(b * 0.017f) + 6 * sinf(b * 0.071f));
    g.rect(i, far, 1, SH - far, rgb(110, 130, 175));
    if (far < 58) g.rect(i, far, 1, 58 - far, rgb(235, 240, 250));
    g.rect(i, near, 1, SH - near, rgb(55, 110, 90));
  }
  for (int i = 0; i < SW; i++) {                // trail
    float wx = camX + i;
    int top = (int)SY(G.ground_at(wx));
    int bump = (int)lroundf(G.bump_at(wx));
    g.rect(i, top, 1, 5, rgb(190, 135, 70));
    g.rect(i, top + 5, 1, SH, rgb(110, 70, 40));
    if (bump > 0) g.rect(i, top - bump, 1, bump, rgb(85, 55, 35));
    long k = (long)wx;
    if (k % 23 < 2) g.rect(i, top + 10 + (k / 23 % 4) * 6, 2, 2, rgb(160, 115, 75));
  }
  for (auto &o : G.obj) {
    if (!o.live) continue;
    int sx = (int)(o.x - camX), sy = (int)SY(o.y);
    if (sx < -20 || sx > SW + 20) continue;
    if (o.type == 1) { g.disc(sx, sy - 3, 6, rgb(75, 75, 85)); g.disc(sx - 2, sy - 5, 2, rgb(150, 150, 160)); }
    else { g.disc(sx, sy, 5, rgb(255, 200, 0)); g.rect(sx - 1, sy - 3, 2, 6, rgb(255, 245, 160)); }
  }

  // bike + rider, in local coords (u forward, v up), origin at ground contact
  float c = cosf(G.ang), s = sinf(G.ang);
  auto PX = [&](float u, float v) { return BX + u * c - v * s; };
  auto PY = [&](float u, float v) { return SY(G.y) - (u * s + v * c); };
  uint16_t blk = rgb(20, 20, 25), red = rgb(230, 40, 40), skin = rgb(240, 190, 140), jersey = rgb(255, 130, 0), pants = rgb(35, 40, 90);
  uint16_t silver = rgb(215, 220, 230), yellow = rgb(255, 225, 40);
  bool down = G.state == CRASH;
  float cr = G.rear.travel - SUS_SAG, cf = G.front.travel - SUS_SAG;       // relative to normal ride height
  auto drop = [&](float u) { float k = (u + 12) / 24; return cr + (cf - cr) * k; };
  auto line = [&](float a, float b, float d, float e, uint16_t col, int w) { g.line(PX(a, b), PY(a, b), PX(d, e), PY(d, e), col, w); };
  // L draws a part of the sprung frame / rider, which sinks with the suspension
  auto L = [&](float a, float b, float d, float e, uint16_t col, int w = 2) { line(a, b - drop(a), d, e - drop(d), col, w); };
  float axle[2];
  for (int k = 0; k < 2; k++) {
    float u = k ? 12 : -12, av = 7;
    if (G.ground) {                                    // each wheel follows its own patch of ground
      float off = G.wheelGround(G.x + u) - (G.y + u * tanf(G.ang));
      av += off > 4 ? 4 : off < -4 ? -4 : off;
    }
    axle[k] = av;
    float cx = PX(u, av), cy = PY(u, av);
    g.ring(cx, cy, 7, blk);
    g.line(cx, cy, cx + cosf(G.wheel) * 5, cy + sinf(G.wheel) * 5, rgb(210, 210, 210), 1);
    g.line(cx, cy, cx - cosf(G.wheel) * 5, cy - sinf(G.wheel) * 5, rgb(210, 210, 210), 1);
  }
  float piv = 8 - drop(-1);
  line(-12, axle[0], -1, piv, red, 2);                 // swingarm
  float mx = -6.5f, my = (axle[0] + piv) / 2;          // rear shock: coil between swingarm and top tube
  float tx = -2, ty = 17 - drop(-2);
  line(mx, my, tx, ty, silver, 1);
  for (int i = 1; i <= 3; i++) {
    float qx = mx + (tx - mx) * i / 4, qy = my + (ty - my) * i / 4;
    line(qx - 1.5f, qy + 1, qx + 1.5f, qy - 1, yellow, 2);
  }
  L(-1, 8, -5, 17, red); L(-5, 17, 7, 17, red); L(-1, 8, 7, 17, red);
  float hx = 7, hy = 20 - drop(7);                     // fork: silver stanchion slides into black lower
  line(12, axle[1], (12 + hx) / 2, (axle[1] + 14) / 2, blk, 3);
  line(hx, hy, (12 + hx) / 2, (axle[1] + 14) / 2, silver, 2);
  L(6, 20, 9, 22, blk); L(-8, 19, -3, 19, blk);
  if (!down) {
    float px = cosf(G.wheel * 0.5f) * 3, py = sinf(G.wheel * 0.5f) * 3;
    L(-5, 21, 2, 17, pants, 3); L(2, 17, -1 + px, 8 + py, pants, 3);
    L(-5, 21, 2, 29, jersey, 4); L(2, 29, 8, 21, skin);
    g.disc((int)PX(5, 34 - drop(5)), (int)PY(5, 34 - drop(5)), 4, skin);
    g.disc((int)PX(5, 36 - drop(5)), (int)PY(5, 36 - drop(5)), 4, red);
  } else {                                       // thrown rider
    float f = fminf(G.t, 0.6f);
    int rx = (int)(BX + 20 + f * 60), ry = (int)(SY(G.ground_at(G.x + 20 + f * 60)) - 5 - sinf(f / 0.6f * 3.14f) * 30);
    g.line(rx - 10, ry, rx + 4, ry, jersey, 4); g.line(rx - 10, ry, rx - 18, ry - 6, pants, 3);
    g.disc(rx + 9, ry, 4, red);
  }

  char buf[32];
  uint16_t white = rgb(255, 255, 255), yel = rgb(255, 225, 60);
  if (G.state != TITLE) {
    g.rect(0, 0, SW, 15, rgb(20, 25, 40));
    snprintf(buf, sizeof buf, "SCORE %d", G.score()); g.text(4, 3, buf, 2, white);
    snprintf(buf, sizeof buf, "%dM", G.meters()); g.text(130, 3, buf, 2, white);
    g.disc(198, 7, 4, yel); snprintf(buf, sizeof buf, "%d", G.coins); g.text(206, 3, buf, 2, yel);
    snprintf(buf, sizeof buf, "%d KMH", (int)(G.vx * 0.18f)); g.text(262, 3, buf, 2, white);
  }
  if (G.state == PLAY) {                          // suspension travel meters
    const Susp *sus[2] = {&G.front, &G.rear};
    for (int k = 0; k < 2; k++) {
      int yy = 149 + k * 10;
      g.rect(2, yy - 2, 70, 10, rgb(20, 25, 40));
      g.text(6, yy - 2 + 1, k ? "R" : "F", 1, white);
      int len = (int)(sus[k]->travel / SUS_TRAVEL * 56);
      g.rect(13, yy, len, 5, len > 50 ? rgb(255, 80, 60) : len > 30 ? yel : rgb(90, 230, 110));
    }
  }
  if (G.state == PLAY && G.msgT > 0) g.center(28, G.msg, 3, yel);
  if (G.state == TITLE) {
    g.center(14, "DOWNHILL MTB", 5, white);
    g.center(120, "HOLD KNOB: PEDAL    SIDE KEY: HOP", 2, white);
    g.center(134, "TURN KNOB: LEAN AND FLIP", 2, white);
    g.center(152, "PRESS KNOB TO RIDE", 2, yel);
  }
  if (G.state == CRASH) {
    g.center(32, "WIPEOUT", 6, rgb(255, 80, 60));
    snprintf(buf, sizeof buf, "SCORE %d   BEST %d", G.score(), G.best); g.center(72, buf, 2, white);
    if (G.t > 0.8f) g.center(150, "PRESS KNOB TO RETRY", 2, yel);
  }
}
