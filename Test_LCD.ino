#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>

// Точная распиновка TFT с обратной стороны платы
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

Adafruit_ST7735 tft = Adafruit_ST7735(&SPI, TFT_CS, TFT_DC, TFT_RST);

// Таблица синусов и буфер строки
int8_t sinTab[256];
uint16_t lineBuf[80];
// Буфер шлейфа радуги (80 x 142 пикселя, нижние 18 пикселей — панель памяти)
uint8_t trailBuf[80 * 142];

// Данные о памяти
uint16_t mcuFlashKB = 0;
uint32_t extFlashMB = 0;

// Чтение реального объёма внешней SPI Flash (W25Qxx)
uint32_t getExternalFlashMB() {
  pinMode(FLASH_CS, OUTPUT);
  pinMode(FLASH_CLK, OUTPUT);
  pinMode(FLASH_DI, OUTPUT);
  pinMode(FLASH_DO, INPUT);
  digitalWrite(FLASH_CS, HIGH);
  digitalWrite(FLASH_CLK, LOW);
  delay(5);

  digitalWrite(FLASH_CS, LOW);
  uint8_t cmd = 0x9F; // Read JEDEC ID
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

// Преобразование HSV (оттенок + яркость) в RGB565
uint16_t hsvToRGB565(uint8_t hue, uint8_t val) {
  if (val == 0) return 0x0000;
  uint8_t region = hue / 43;
  uint8_t rem = (hue - (region * 43)) * 6;
  uint8_t r, g, b;

  switch (region) {
    case 0:  r = 255; g = rem; b = 0; break;
    case 1:  r = 255 - rem; g = 255; b = 0; break;
    case 2:  r = 0; g = 255; b = rem; break;
    case 3:  r = 0; g = 255 - rem; b = 255; break;
    case 4:  r = rem; g = 0; b = 255; break;
    default: r = 255; g = 0; b = 255 - rem; break;
  }

  r = (r * val) >> 8;
  g = (g * val) >> 8;
  b = (b * val) >> 8;

  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

// Рисуем нижнюю информационную плашку с памятью (высота 18 пикселей: Y = 142..159)
void drawBottomMemoryBar() {
  tft.fillRect(0, 142, 80, 18, 0x0841); // Тёмно-фиолетовая подложка
  tft.drawFastHLine(0, 142, 80, ST77XX_MAGENTA);

  tft.setTextSize(1);
  // Первая строка: внутренняя Flash и RAM
  tft.setCursor(2, 144);
  tft.setTextColor(ST77XX_CYAN);
  tft.print("F:");
  tft.setTextColor(ST77XX_WHITE);
  tft.print(mcuFlashKB);
  tft.print("K ");

  tft.setTextColor(ST77XX_YELLOW);
  tft.print("R:");
  tft.setTextColor(ST77XX_WHITE);
  tft.print("20K");

  // Вторая строка: внешняя SPI флешка W25Q
  tft.setCursor(2, 152);
  tft.setTextColor(ST77XX_GREEN);
  tft.print("W25Q: ");
  if (extFlashMB > 0) {
    tft.setTextColor(ST77XX_WHITE);
    tft.print(extFlashMB);
    tft.print(" MB");
  } else {
    tft.setTextColor(ST77XX_RED);
    tft.print("NONE");
  }
}

void setup() {
  __HAL_RCC_AFIO_CLK_ENABLE();
  __HAL_AFIO_REMAP_SWJ_NOJTAG();

  SPI.setSCLK(TFT_SCLK);
  SPI.setMOSI(TFT_MOSI);
  SPI.begin();

  for (int i = 0; i < 256; i++) {
    sinTab[i] = (int8_t)(sin(i * 2.0 * PI / 256.0) * 127.0);
  }

  memset(trailBuf, 0, sizeof(trailBuf));

  // Считываем реальные объёмы памяти
  mcuFlashKB = *(uint16_t*)0x1FFFF7E0;
  extFlashMB = getExternalFlashMB();

  tft.initR(INITR_MINI160x80);
  tft.invertDisplay(true);
  tft.setRotation(0);
  tft.fillScreen(ST77XX_BLACK);

  // Отрисовываем нижнюю панель с данными о памяти
  drawBottomMemoryBar();
}

uint16_t frame = 0;

void loop() {
  // Фаза морфинга (0..255): плавно превращает бабочку в сплошной радужный поток и обратно
  uint8_t morphWave = (uint8_t)(sinTab[(uint8_t)(frame)] + 128);
  // Насколько сильно бабочка рассыпается в радугу (0 = чёткая бабочка, 255 = чистая радуга)
  uint8_t rainbowBurst = (morphWave > 170) ? (morphWave - 170) * 3 : 0;

  // Траектория полёта бабочки (восьмёрка по экрану)
  int bx = 40 + (sinTab[(uint8_t)(frame * 2)] * 22) / 127;
  int by = 68 + (sinTab[(uint8_t)(frame * 3)] * 36) / 127;

  // Угол взмаха крыльев (сжатие крыльев по оси X от 0.25 до 1.0)
  int flap = 55 + abs(sinTab[(uint8_t)(frame * 11)]) * 72 / 127; // 55..127

  // 1. Затухание и сдвиг радужного шлейфа вниз (эффект полёта вверх)
  for (int y = 141; y > 0; y--) {
    for (int x = 0; x < 80; x++) {
      uint8_t prev = trailBuf[(y - 1) * 80 + x];
      // При взрыве в радугу шлейф не затухает, а заливает всё кислотными волнами
      if (rainbowBurst > 120) {
        trailBuf[y * 80 + x] = (uint8_t)(x * 4 + y * 3 + frame * 6);
      } else {
        trailBuf[y * 80 + x] = (prev > 4) ? (prev - 4) : 0;
      }
    }
  }

  // 2. Отрисовка крыльев и тела бабочки в буфер шлейфа
  int wingSpan = (28 * flap) / 127;
  for (int dy = -24; dy <= 24; dy++) {
    for (int dx = -wingSpan; dx <= wingSpan; dx++) {
      int px = bx + dx;
      int py = by + dy;
      if (px < 0 || px >= 80 || py < 0 || py >= 142) continue;

      // Масштабируем X обратно для расчёта формы крыла
      int ux = (abs(dx) * 127) / (flap > 10 ? flap : 10);
      int uy = dy;

      bool inside = false;
      // Тело бабочки
      if (abs(dx) <= 1 && abs(dy) <= 14) {
        inside = true;
      }
      // Верхнее крыло (крупное, вытянутое вверх)
      else if (uy <= 3 && ux > 1) {
        int distTop = (ux - 13) * (ux - 13) + (uy + 9) * (uy + 9);
        if (distTop <= 155) inside = true;
      }
      // Нижнее крыло (округлое, поменьше)
      else if (uy > 3 && ux > 1) {
        int distBot = (ux - 10) * (ux - 10) + (uy - 11) * (uy - 11);
        if (distBot <= 95) inside = true;
      }

      if (inside) {
        // Внутри крыльев бегут психоделические узоры
        uint8_t pattern = (uint8_t)(ux * 9 + uy * 7 - frame * 8);
        // При трансформации крылья рассыпаются в радужные искры
        if (rainbowBurst == 0 || ((px + py + frame) % 3 != 0)) {
          trailBuf[py * 80 + px] = 100 + (pattern % 155);
        }
      }
    }
  }

  // 3. Вывод кадра на экран (верхние 142 строки, не трогая панель памяти снизу)
  tft.startWrite();
  tft.setAddrWindow(0, 0, 80, 142);

  for (int y = 0; y < 142; y++) {
    for (int x = 0; x < 80; x++) {
      uint8_t intensity = trailBuf[y * 80 + x];
      if (intensity == 0) {
        // Лёгкий фоновый космос с мерцающими радужными точками
        uint8_t bgWave = sinTab[(uint8_t)(x * 3 + y * 2 + frame * 2)];
        if (bgWave > 118) {
          lineBuf[x] = hsvToRGB565((uint8_t)(x * 5 + frame * 4), 110);
        } else {
          lineBuf[x] = 0x0000;
        }
      } else {
        // Кислотный радужный градиент бабочки и её хвоста
        uint8_t hue = (uint8_t)(y * 3 + x * 4 - frame * 6 + intensity);
        uint8_t brightness = (intensity > 220) ? 255 : (intensity + 35);
        lineBuf[x] = hsvToRGB565(hue, brightness);
      }
    }
    tft.writePixels(lineBuf, 80, true);
  }
  tft.endWrite();

  frame++;
}
