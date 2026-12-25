#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>

// Пины TFT дисплея с обратной стороны платы
#define TFT_SCLK PB3
#define TFT_DC   PB4
#define TFT_MOSI PB5
#define TFT_RST  PB6
#define TFT_CS   PB7

// Пины внешней флеш-памяти W25Q с обратной стороны платы
#define FLASH_CS   PB12
#define FLASH_CLK  PB13
#define FLASH_DO   PB14
#define FLASH_DI   PB15

// Встроенная кнопка KEY на плате (активный уровень HIGH)
#define BTN_KEY    PA0

Adafruit_ST7735 tft = Adafruit_ST7735(&SPI, TFT_CS, TFT_DC, TFT_RST);

// Таблицы и буферы
int8_t sinTab[256];
uint16_t lineBuf[80];
uint8_t butterflyBuf[80 * 142];

uint16_t mcuFlashKB = 0;
uint32_t extFlashMB = 0;

// Управление кнопкой и сценами
bool isPaused = false;
uint8_t manualScene = 0;
uint32_t frame = 0;

volatile uint8_t irqClickCount = 0;
volatile uint32_t irqLastClickTime = 0;

// Аппаратное прерывание по нажатию кнопки KEY (переход LOW -> HIGH)
void onKeyPressIRQ() {
  uint32_t now = millis();
  if (now - irqLastClickTime > 120) {
    irqClickCount++;
    irqLastClickTime = now;
  }
}

// Чтение объёма внешней SPI Flash (W25Qxx)
uint32_t getExternalFlashMB() {
  pinMode(FLASH_CS, OUTPUT);
  pinMode(FLASH_CLK, OUTPUT);
  pinMode(FLASH_DI, OUTPUT);
  pinMode(FLASH_DO, INPUT);
  digitalWrite(FLASH_CS, HIGH);
  digitalWrite(FLASH_CLK, LOW);
  delay(5);

  digitalWrite(FLASH_CS, LOW);
  uint8_t cmd = 0x9F;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(FLASH_DI, (cmd >> i) & 1);
    digitalWrite(FLASH_CLK, HIGH);
    digitalWrite(FLASH_CLK, LOW);
  }

  uint8_t id[3] = {0, 0, 0};
  for (int b = 0; b < 3; b++) {
    for (int i = 7; i >= 0; i--) {
      digitalWrite(FLASH_CLK, HIGH);
      if (digitalRead(FLASH_DO)) id[b] |= (1 << i);
      digitalWrite(FLASH_CLK, LOW);
    }
  }
  digitalWrite(FLASH_CS, HIGH);

  if (id[2] >= 0x11 && id[2] <= 0x19) {
    return (1UL << id[2]) / (1024UL * 1024UL);
  }
  return 0;
}

// Кислотная палитра
uint16_t acidColorRGB565(uint8_t phase, uint8_t val, bool neonPinkBias) {
  if (val == 0) return 0x0000;
  uint8_t r, g, b;

  if (neonPinkBias) {
    uint8_t wave = sinTab[phase] + 128;
    uint8_t wave2 = sinTab[(uint8_t)(phase + 85)] + 128;
    r = (wave > 40) ? wave : 40;
    g = (wave2 > 190) ? (wave2 - 190) * 3 : 0;
    b = 140 + (wave2 >> 1);
  } else {
    uint8_t region = phase / 43;
    uint8_t rem = (phase - (region * 43)) * 6;
    switch (region) {
      case 0:  r = 255; g = rem; b = 80; break;
      case 1:  r = 255 - rem; g = 255; b = 120; break;
      case 2:  r = 40; g = 255; b = rem; break;
      case 3:  r = 80; g = 255 - rem; b = 255; break;
      case 4:  r = rem; g = 0; b = 255; break;
      default: r = 255; g = 0; b = 255 - rem; break;
    }
  }

  r = (r * val) >> 8;
  g = (g * val) >> 8;
  b = (b * val) >> 8;
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

// Нижняя панель с данными о памяти и статусом
void drawBottomMemoryBar() {
  tft.fillRect(0, 142, 80, 18, 0x1004);
  tft.drawFastHLine(0, 142, 80, 0xF81F);

  tft.setTextSize(1);
  tft.setCursor(2, 144);
  tft.setTextColor(0xF81F);
  tft.print("F:");
  tft.setTextColor(ST77XX_WHITE);
  tft.print(mcuFlashKB);
  tft.print("K ");

  tft.setTextColor(0x07FF);
  tft.print("R:20K");

  tft.setCursor(2, 152);
  tft.setTextColor(0xB81F);
  tft.print("W25Q:");
  if (extFlashMB > 0) {
    tft.setTextColor(0x07FF);
    tft.print(extFlashMB);
    tft.print("M");
  } else {
    tft.setTextColor(ST77XX_RED);
    tft.print("NO");
  }

  tft.setCursor(60, 152);
  if (isPaused) {
    tft.setTextColor(ST77XX_GREEN);
    tft.print("||");
  } else {
    tft.setTextColor(0xF81F);
    tft.print("#");
    tft.print(manualScene + 1);
  }
}

// Обработка кликов кнопки KEY
void handleButton() {
  if (irqClickCount == 0) return;

  if (millis() - irqLastClickTime > 450) {
    noInterrupts();
    uint8_t clicks = irqClickCount;
    irqClickCount = 0;
    interrupts();

    if (clicks >= 2) {
      // 2 клика: переключение сцены
      manualScene = (manualScene + 1) % 4;
      frame = manualScene * 320;
      isPaused = false;
    } else {
      // 1 клик: пауза / продолжение
      isPaused = !isPaused;
    }
    drawBottomMemoryBar();
  }
}

// Детальный махаон без шлейфа
void renderDetailedButterfly(int bx, int by, int flap, uint16_t t, uint8_t dissolve) {
  memset(butterflyBuf, 0, sizeof(butterflyBuf));

  int wingW = (34 * flap) / 127;
  for (int dy = -28; dy <= 30; dy++) {
    for (int dx = -wingW; dx <= wingW; dx++) {
      int px = bx + dx;
      int py = by + dy;
      if (px < 0 || px >= 80 || py < 0 || py >= 142) continue;

      int ax = abs(dx);
      int ux = (ax * 127) / (flap > 12 ? flap : 12);
      int uy = dy;

      uint8_t pixelVal = 0;

      if (uy >= -25 && uy <= -15 && abs(ux - (-uy - 13) / 2) <= 0 && ax > 0) {
        pixelVal = 250;
      } else if (ax <= 1 && uy >= -15 && uy <= 16) {
        pixelVal = (uy % 3 == 0) ? 180 : 255;
      } else if (ux >= 2 && uy >= -24 && uy <= 3) {
        int maxUyTop = -2 - (ux * 21) / 33;
        int minUyBot = 3 - (ux * 4) / 33;
        if (uy >= maxUyTop && uy <= minUyBot && ux <= 33) {
          bool isVein = (abs(uy * 3 + ux * 2) % 11 == 0) || (ux > 29);
          uint8_t pattern = (uint8_t)(ux * 8 - uy * 6 + t * 7);
          pixelVal = isVein ? 75 : (145 + (pattern % 110));
        }
      } else if (ux >= 2 && uy > 3 && uy <= 29) {
        int distLow = (ux - 11) * (ux - 11) + (uy - 12) * (uy - 12);
        bool isMainLow = (distLow <= 135 && ux <= 22);
        bool isTail = (ux >= 11 && ux <= 14 && uy >= 21 && uy <= 28 - (ux - 11));
        
        if (isMainLow || isTail) {
          int eyeDist = (ux - 12) * (ux - 12) + (uy - 14) * (uy - 14);
          if (eyeDist <= 9) {
            pixelVal = 255;
          } else if (eyeDist <= 18) {
            pixelVal = 85;
          } else {
            uint8_t pattern = (uint8_t)(ux * 10 + uy * 9 - t * 8);
            pixelVal = 135 + (pattern % 115);
          }
        }
      }

      if (pixelVal > 0) {
        if (dissolve == 0 || ((px * 7 + py * 13 + t) & 255) > dissolve) {
          butterflyBuf[py * 80 + px] = pixelVal;
        }
      }
    }
  }
}

void setup() {
  __HAL_RCC_AFIO_CLK_ENABLE();
  __HAL_AFIO_REMAP_SWJ_NOJTAG();

  // Настраиваем кнопку KEY с подтяжкой к земле (INPUT_PULLDOWN)
  pinMode(BTN_KEY, INPUT_PULLDOWN);
  delay(50);

  SPI.setSCLK(TFT_SCLK);
  SPI.setMOSI(TFT_MOSI);
  SPI.begin();

  for (int i = 0; i < 256; i++) {
    sinTab[i] = (int8_t)(sin(i * 2.0 * PI / 256.0) * 127.0);
  }
  memset(butterflyBuf, 0, sizeof(butterflyBuf));

  mcuFlashKB = *(uint16_t*)0x1FFFF7E0;
  extFlashMB = getExternalFlashMB();

  tft.initR(INITR_MINI160x80);
  tft.invertDisplay(true);
  tft.setRotation(0);
  tft.fillScreen(ST77XX_BLACK);

  // Сбрасываем счётчики кликов перед запуском прерывания, чтобы старт всегда шёл без паузы
  irqClickCount = 0;
  irqLastClickTime = millis();
  isPaused = false;
  attachInterrupt(digitalPinToInterrupt(BTN_KEY), onKeyPressIRQ, RISING);

  drawBottomMemoryBar();
}

void loop() {
  handleButton();

  if (isPaused) {
    delay(10);
    return;
  }

  uint16_t sceneLen = 320;
  uint8_t scene = (frame / sceneLen) % 4;
  
  if (scene != manualScene) {
    manualScene = scene;
    drawBottomMemoryBar();
  }

  uint16_t scenePos = frame % sceneLen;
  uint8_t blend = (scenePos > (sceneLen - 64)) ? ((scenePos - (sceneLen - 64)) * 4) : 0;

  if (scene == 0 || (scene == 3 && blend > 0)) {
    int bx = 40 + (sinTab[(uint8_t)(frame * 2)] * 18) / 127;
    int by = 66 + (sinTab[(uint8_t)(frame * 3)] * 32) / 127;
    int flap = 45 + abs(sinTab[(uint8_t)(frame * 10)]) * 82 / 127;
    uint8_t dissolve = (scene == 0) ? blend : (255 - blend);
    renderDetailedButterfly(bx, by, flap, frame, dissolve);
  }

  tft.startWrite();
  tft.setAddrWindow(0, 0, 80, 142);

  for (int y = 0; y < 142; y++) {
    uint8_t py1 = sinTab[(uint8_t)(y * 3 + frame * 2)];
    uint8_t py2 = sinTab[(uint8_t)(y * 2 - frame * 3)];

    for (int x = 0; x < 80; x++) {
      uint16_t colA = 0, colB = 0;

      for (int pass = 0; pass < (blend > 0 ? 2 : 1); pass++) {
        uint8_t curS = (pass == 0) ? scene : ((scene + 1) % 4);
        uint16_t c = 0;

        if (curS == 0) {
          uint8_t val = butterflyBuf[y * 80 + x];
          if (val > 0) {
            uint8_t hue = (uint8_t)(y * 3 + x * 4 - frame * 5 + val);
            c = acidColorRGB565(hue, val, false);
          } else {
            uint8_t star = sinTab[(uint8_t)(x * 11 + y * 7 + frame * 2)];
            c = (star > 122) ? acidColorRGB565((uint8_t)(x * 9 + frame * 3), 130, true) : 0x0000;
          }
        } else if (curS == 1) {
          uint8_t px1 = sinTab[(uint8_t)(x * 4 + frame * 2)];
          uint8_t px2 = sinTab[(uint8_t)((x + y) * 3 - frame * 4)];
          uint8_t phase = (uint8_t)(py1 + py2 + px1 + px2 + frame * 4);
          c = acidColorRGB565(phase, 255, true);
        } else if (curS == 2) {
          int dx = x - 40;
          int dy = y - 71;
          uint16_t dist = dx * dx + dy * dy;
          uint8_t tunnel = (uint8_t)((2400 / (dist + 18)) + frame * 6 + ((dx ^ dy) >> 1));
          c = acidColorRGB565(tunnel, 255, (tunnel & 32) != 0);
        } else {
          int mx = abs(x - 40);
          int my = abs(y - 71);
          uint8_t k1 = sinTab[(uint8_t)(mx * 5 - frame * 3)];
          uint8_t k2 = sinTab[(uint8_t)(my * 5 + frame * 3)];
          uint8_t k3 = sinTab[(uint8_t)((mx + my) * 4 - frame * 5)];
          uint8_t phase = (uint8_t)(k1 + k2 + k3);
          c = acidColorRGB565(phase, 255, (mx + my) % 16 < 8);
        }

        if (pass == 0) colA = c;
        else colB = c;
      }

      if (blend == 0) {
        lineBuf[x] = colA;
      } else {
        uint8_t invB = 255 - blend;
        uint8_t r = (((colA >> 11) & 0x1F) * invB + ((colB >> 11) & 0x1F) * blend) >> 8;
        uint8_t g = (((colA >> 5) & 0x3F) * invB + ((colB >> 5) & 0x3F) * blend) >> 8;
        uint8_t b = ((colA & 0x1F) * invB + (colB & 0x1F) * blend) >> 8;
lineBuf[x] = (r << 11) | (g << 5) | b;
}
}
tft.writePixels(lineBuf, 80, true);
}
tft.endWrite();
frame++;
}
