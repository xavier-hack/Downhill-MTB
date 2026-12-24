// Downhill MTB for LilyGO T-Embed CC1101 / CC1101 Plus
// No extra libraries needed. Board: ESP32S3 Dev Module, USB CDC On Boot: Enabled
#include <Arduino.h>
#include <SPI.h>
#include <Preferences.h>
#include "game.h"

#define SOUND_ON   1       // 0 = silent
#define ENC_DIR    1       // set to -1 if leaning is backwards
#define SCREEN_ROT 0xA0    // use 0x60 if the picture is upside down

#define PIN_PWR 15
#define PIN_BL  21
#define PIN_CS  41
#define PIN_DC  16
#define PIN_RST 40
#define PIN_SCK 11
#define PIN_MOSI 9
#define PIN_MISO 10
#define PIN_ENC_A 4
#define PIN_ENC_B 5
#define PIN_ENC_KEY 0
#define PIN_SIDE_KEY 6

#if SOUND_ON && ESP_ARDUINO_VERSION_MAJOR >= 3
#include <ESP_I2S.h>
I2SClass i2s;
volatile int sfxReq = 0;
void soundTask(void *) {
  static int16_t buf[128];
  for (;;) {
    int s = sfxReq; sfxReq = 0;
    int f0 = 0, f1 = 0, ms = 0;
    if (s == S_HOP)   { f0 = 300;  f1 = 700;  ms = 90; }
    if (s == S_COIN)  { f0 = 1200; f1 = 1800; ms = 70; }
    if (s == S_FLIP)  { f0 = 500;  f1 = 1500; ms = 260; }
    if (s == S_CRASH) { f0 = 250;  f1 = 60;   ms = 450; }
    if (!ms) { vTaskDelay(5); continue; }
    int total = 16 * ms; float ph = 0;
    for (int done = 0; done < total; done += 128) {
      int f = f0 + (long)(f1 - f0) * done / total;
      for (int i = 0; i < 128; i++) { ph += f / 16000.0f; if (ph >= 1) ph -= 1; buf[i] = ph < 0.5f ? 2500 : -2500; }
      i2s.write((uint8_t *)buf, sizeof buf);
    }
    memset(buf, 0, sizeof buf);
    for (int i = 0; i < 8; i++) i2s.write((uint8_t *)buf, sizeof buf);
  }
}
void soundBegin() {
  i2s.setPins(46, 40, 7);   // BCLK, LRCLK, DOUT
  if (i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO))
    xTaskCreatePinnedToCore(soundTask, "snd", 4096, nullptr, 1, nullptr, 0);
}
void playSfx(int s) { sfxReq = s; }
#else
void soundBegin() {}
void playSfx(int) {}
#endif

// ---------- minimal ST7789 driver ----------
static uint16_t fb[SW * SH];
SPISettings tftSpi(40000000, MSBFIRST, SPI_MODE0);

void cmd(uint8_t c, const uint8_t *d = nullptr, int n = 0) {
  SPI.beginTransaction(tftSpi);
  digitalWrite(PIN_CS, LOW);
  digitalWrite(PIN_DC, LOW);
  SPI.write(c);
  digitalWrite(PIN_DC, HIGH);
  for (int i = 0; i < n; i++) SPI.write(d[i]);
  digitalWrite(PIN_CS, HIGH);
  SPI.endTransaction();
}
void tftBegin() {
  pinMode(PIN_CS, OUTPUT); digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_DC, OUTPUT);
  pinMode(PIN_RST, OUTPUT);
  digitalWrite(PIN_RST, LOW); delay(20); digitalWrite(PIN_RST, HIGH); delay(120);
  cmd(0x01); delay(150);                    // software reset
  cmd(0x11); delay(120);                    // sleep out
  uint8_t v = 0x55; cmd(0x3A, &v, 1);       // 16-bit colour
  v = SCREEN_ROT;   cmd(0x36, &v, 1);       // landscape
  cmd(0x21);                                // inversion on
  cmd(0x13);
  cmd(0x29); delay(20);
}
void tftPush() {
  uint8_t col[4] = {0, 0, (SW - 1) >> 8, (SW - 1) & 0xFF};
  uint8_t row[4] = {0, 35, 0, 35 + SH - 1};  // 170px panel is offset by 35
  cmd(0x2A, col, 4);
  cmd(0x2B, row, 4);
  static uint8_t line[SW * 2];
  SPI.beginTransaction(tftSpi);
  digitalWrite(PIN_CS, LOW);
  digitalWrite(PIN_DC, LOW);
  SPI.write(0x2C);
  digitalWrite(PIN_DC, HIGH);
  for (int y = 0; y < SH; y++) {
    for (int x = 0; x < SW; x++) {
      uint16_t p = fb[y * SW + x];
      line[x * 2] = p >> 8; line[x * 2 + 1] = p & 0xFF;
    }
    SPI.writeBytes(line, sizeof line);
  }
  digitalWrite(PIN_CS, HIGH);
  SPI.endTransaction();
}

// ---------- input ----------
volatile int encSteps = 0;
volatile uint8_t encState = 0;
void IRAM_ATTR encISR() {
  static const DRAM_ATTR int8_t table[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  encState = ((encState << 2) | (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B)) & 0x0F;
  encSteps += table[encState];
}

Game game;
Preferences prefs;
bool lastKnob = false, lastSide = false;
uint32_t lastUs;

void setup() {
  pinMode(PIN_PWR, OUTPUT); digitalWrite(PIN_PWR, HIGH);
  // deselect everything else on the shared SPI bus (CC1101, SD, nRF24)
  const int others[] = {12, 13, 44};
  for (int p : others) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  tftBegin();

  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_KEY, INPUT_PULLUP);
  pinMode(PIN_SIDE_KEY, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);

  prefs.begin("mtb", false);
  game.reset(esp_random());
  game.best = prefs.getInt("best", 0);
  soundBegin();

  render(game, fb); tftPush();
  pinMode(PIN_BL, OUTPUT); digitalWrite(PIN_BL, HIGH);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  if (now - lastUs < 33000) { delay(1); return; }      // ~30 fps
  float dt = (now - lastUs) / 1e6f;
  if (dt > 0.05f) dt = 0.05f;
  lastUs = now;

  bool knob = !digitalRead(PIN_ENC_KEY);
  bool side = !digitalRead(PIN_SIDE_KEY);
  noInterrupts(); int steps = encSteps; encSteps = 0; interrupts();

  Input in;
  in.pedal = knob;
  in.hop = side && !lastSide;
  in.press = knob && !lastKnob;
  in.lean = steps * ENC_DIR;
  lastKnob = knob; lastSide = side;

  State before = game.state;
  game.update(dt, in);
  if (game.sfx) { playSfx(game.sfx); game.sfx = S_NONE; }
  if (before == PLAY && game.state == CRASH && game.best > prefs.getInt("best", 0))
    prefs.putInt("best", game.best);

  render(game, fb);
  tftPush();
}
