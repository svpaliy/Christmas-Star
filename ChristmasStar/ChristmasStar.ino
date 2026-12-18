// =====================================================================
//  Різдвяна зірка: 8 променів × 8 WS2812 + 1 світлодіод у центрі = 65
//  Плата: ESP32-S3-Zero  ·  бібліотека: FastLED (3.7+)
//
//  Ланцюжок (зигзаг):
//    промінь 0 (вгору): DIN у центрі  → DOUT на кінці
//    промінь 1:         DIN на кінці  → DOUT у центрі
//    ...
//    промінь 7:         DIN на кінці  → DOUT у центрі → 65-й світлодіод (центр)
//
//  Палітри:
//    • пастельна – світлі тони, близькі до білого (основна)
//    • синьо-жовта – час від часу, на 30–60 с, з плавним переходом
//
//  Керування кнопкою BOOT (GPIO0):
//    1 коротке натискання – наступний ефект (останній пункт = авто-цикл)
//    2 швидкі натискання  – палітра: авто / тільки пастельна / тільки синьо-жовта
//    довге (>0.7 с)       – наступна яскравість
// =====================================================================
#include <FastLED.h>

// ---------- Налаштування ----------
#define LED_PIN        5       // GPIO даних (через перетворювач рівнів). НЕ GPIO21 – там вбудований LED плати.
#define BUTTON_PIN     0       // кнопка BOOT
#define RAYS           8
#define PER_RAY        8
#define RAY_LEDS       (RAYS * PER_RAY)       // 64
#define NUM_LEDS       (RAY_LEDS + 1)         // 65
#define CENTER_LED     RAY_LEDS               // індекс 64 – останній у ланцюжку

#define MAX_MILLIAMPS  1500    // ліміт струму (для блока 5 В / 2 А)
#define STARTUP_TEST   true
#define AUTO_SECONDS   25      // тривалість ефекту в авто-циклі

// Якщо перший промінь підключено «навпаки» (DIN на кінці променя), поставте false
#define RAY0_DIN_AT_CENTER true

// Пастельні кольори майже білі, тому вони «їдять» багато струму – рівні нижчі, ніж у кольорових ефектів
const uint8_t BRIGHTNESS_LEVELS[] = {30, 60, 100, 160};
uint8_t brightnessIdx = 1;

CRGB leds[NUM_LEDS];

// ---------- Палітри ----------
// Підкоригуйте під свої смужки (WS2812 різних партій відрізняються по відтінку)
const CRGB UA_BLUE   = CRGB(0, 70, 255);
const CRGB UA_YELLOW = CRGB(255, 170, 0);

CRGBPalette16 pastelPal, uaPal;       // джерела
CRGBPalette16 pal, targetPal;         // поточна (плавно тече до цільової)

enum PalPolicy : uint8_t { POL_AUTO, POL_PASTEL, POL_UA };
PalPolicy policy = POL_AUTO;
bool uaActive = false;
uint32_t paletteSwitchAt = 0;

void buildPalettes() {
    const CRGB pastel[8] = {
        CRGB(255, 205, 160),   // тепло-білий
        CRGB(255, 160, 195),   // пастельно-рожевий
        CRGB(255, 240, 170),   // лимонний
        CRGB(165, 255, 205),   // м'ята
        CRGB(160, 205, 255),   // небесний
        CRGB(205, 175, 255),   // лаванда
        CRGB(205, 230, 255),   // холодно-білий
        CRGB(255, 190, 155)    // персик
    };
    CRGB p[16];
    for (uint8_t i = 0; i < 16; i++) p[i] = pastel[i % 8];
    pastelPal = CRGBPalette16(p);

    CRGB mid = blend(UA_BLUE, UA_YELLOW, 128);
    CRGB u[16];
    for (uint8_t i = 0; i < 16; i++) {
        if (i < 7) u[i] = UA_BLUE;
        else if (i == 7 || i == 15) u[i] = mid;
        else u[i] = UA_YELLOW;
    }
    uaPal = CRGBPalette16(u);

    pal = pastelPal;
    targetPal = pastelPal;
}

void schedulePalette() {
    uint32_t ms = millis();
    if (policy == POL_AUTO) {
        if ((int32_t)(ms - paletteSwitchAt) >= 0) {
            uaActive = !uaActive;
            paletteSwitchAt = ms + (uaActive ? random16(30, 60) : random16(90, 180)) * 1000UL;
        }
    } else {
        uaActive = (policy == POL_UA);
    }
    targetPal = uaActive ? uaPal : pastelPal;
    nblendPaletteTowardPalette(pal, targetPal, 24);   // плавний перехід ~3 с
}

inline CRGB pc(uint8_t index, uint8_t bright = 255) {
    return ColorFromPalette(pal, index, bright, LINEARBLEND);
}

// м'яка яскравість: не дає чорних провалів (60..255)
inline uint8_t softV(uint8_t x) { return 60 + scale8(x, 195); }

// ---------- Відображення «промінь + позиція» → індекс у ланцюжку ----------
// ray: 0..7 (0 – верхній, далі проти годинникової), pos: 0 – біля центру, 7 – вістря
inline uint16_t idx(uint8_t ray, uint8_t pos) {
    ray %= RAYS;
    bool dinAtCenter = (ray & 1) ? !RAY0_DIN_AT_CENTER : RAY0_DIN_AT_CENTER;
    return (uint16_t)ray * PER_RAY + (dinAtCenter ? pos : (PER_RAY - 1 - pos));
}
// відстань від центру: центр = 0, далі 1..8 вздовж променя
inline uint8_t dist(uint8_t pos) { return pos + 1; }

// ---------- Ефекти ----------
// 1. Хвилі від центральної точки до вістер
void fxWaves(uint32_t t) {
    uint8_t shift = t >> 2, hue = t >> 5;
    for (uint8_t r = 0; r < RAYS; r++)
        for (uint8_t p = 0; p < PER_RAY; p++) {
            uint8_t d = dist(p);
            leds[idx(r, p)] = pc(hue + d * 10, softV(sin8((uint8_t)(d * 28 - shift))));
        }
    leds[CENTER_LED] = pc(hue, softV(sin8((uint8_t)(-shift))));
}

// 2. Коло: кольори палітри обертаються по променях
void fxSwirl(uint32_t t) {
    uint8_t base = t >> 4;
    for (uint8_t r = 0; r < RAYS; r++)
        for (uint8_t p = 0; p < PER_RAY; p++)
            leds[idx(r, p)] = pc((uint8_t)(base + r * (256 / RAYS) + p * 6), 255 - p * 8);
    leds[CENTER_LED] = pc(base + 128, 255);
}

// 3. Іскри: випадкові спалахи кольорами палітри, що повільно згасають
void fxTwinkle(uint32_t t) {
    fadeToBlackBy(leds, NUM_LEDS, 20);
    if (random8() < 80) leds[random16(NUM_LEDS)] = pc(random8(), 255);
}

// 4. Біжить промінь по колу зі шлейфом
void fxChase(uint32_t t) {
    fadeToBlackBy(leds, NUM_LEDS, 18);
    uint8_t head = (t / 120) % RAYS;
    uint8_t hue = t >> 4;
    for (uint8_t p = 0; p < PER_RAY; p++)
        leds[idx(head, p)] = pc(hue + p * 8, 255);
    leds[CENTER_LED] = pc(hue, beatsin8(30, 80, 255));
}

// 5. Повільне дихання з дрейфом кольору
void fxBreath(uint32_t t) {
    uint8_t b = beatsin8(9, 50, 255);
    uint8_t drift = t >> 6;
    for (uint8_t r = 0; r < RAYS; r++)
        for (uint8_t p = 0; p < PER_RAY; p++)
            leds[idx(r, p)] = pc(drift + r * 8 + p * 4, b);
    leds[CENTER_LED] = pc(drift, b);
}

// 6. Серпанок: плавний шум кольору й яскравості
void fxAurora(uint32_t t) {
    for (uint8_t r = 0; r < RAYS; r++)
        for (uint8_t p = 0; p < PER_RAY; p++) {
            uint8_t n = inoise8(r * 70, p * 60, t / 8);
            uint8_t v = inoise8(r * 50 + 1000, p * 40, t / 6);
            leds[idx(r, p)] = pc((uint8_t)(n * 2 + (t >> 5)), softV(v));
        }
    leds[CENTER_LED] = pc((uint8_t)(t >> 5), softV(inoise8(0, 0, t / 6)));
}

typedef void (*Effect)(uint32_t);
const Effect EFFECTS[] = {fxWaves, fxSwirl, fxTwinkle, fxChase, fxBreath, fxAurora};
const char* const NAMES[] = {"Хвилі", "Коло", "Іскри", "Біг", "Дихання", "Серпанок"};
const uint8_t NUM_EFFECTS = sizeof(EFFECTS) / sizeof(EFFECTS[0]);

// режим 0..NUM_EFFECTS-1 – фіксований ефект, NUM_EFFECTS – автоматичний цикл
uint8_t mode = NUM_EFFECTS;
uint8_t autoIdx = 0;

void printMode() {
    Serial.print("Режим: ");
    if (mode == NUM_EFFECTS) Serial.println("авто");
    else Serial.println(NAMES[mode]);
}

void nextMode() {
    mode = (mode + 1) % (NUM_EFFECTS + 1);
    FastLED.clear();
    printMode();
}

void nextPolicy() {
    policy = (PalPolicy)((policy + 1) % 3);
    if (policy == POL_AUTO) {                    // почати з пастельної
        uaActive = false;
        paletteSwitchAt = millis() + random16(60, 120) * 1000UL;
    }
    Serial.print("Палітра: ");
    Serial.println(policy == POL_AUTO ? "авто" : policy == POL_PASTEL ? "пастельна" : "синьо-жовта");
}

void nextBrightness() {
    brightnessIdx = (brightnessIdx + 1) % sizeof(BRIGHTNESS_LEVELS);
    FastLED.setBrightness(BRIGHTNESS_LEVELS[brightnessIdx]);
    Serial.print("Яскравість: ");
    Serial.println(BRIGHTNESS_LEVELS[brightnessIdx]);
}

void handleButton() {
    static bool prev = HIGH;
    static uint32_t pressedAt = 0, lastClickAt = 0;
    static bool longDone = false, waitingSecond = false;
    bool now = digitalRead(BUTTON_PIN);
    uint32_t ms = millis();

    if (prev == HIGH && now == LOW) { pressedAt = ms; longDone = false; }
    if (now == LOW && !longDone && ms - pressedAt > 700) {
        longDone = true; waitingSecond = false; nextBrightness();
    }
    if (prev == LOW && now == HIGH && !longDone && ms - pressedAt > 30) {
        if (waitingSecond && ms - lastClickAt < 350) { waitingSecond = false; nextPolicy(); }
        else { waitingSecond = true; lastClickAt = ms; }
    }
    if (waitingSecond && now == HIGH && ms - lastClickAt >= 350) {
        waitingSecond = false; nextMode();
    }
    prev = now;
}

// Перевірка ланцюжка: по черзі загораються світлодіоди 0..64.
// Очікується: промінь 0 від центру до вістря, промінь 1 від вістря до центру, ... і останнім білий центр.
void startupTest() {
    for (uint16_t i = 0; i < NUM_LEDS; i++) {
        leds[i] = (i < RAY_LEDS) ? CRGB(CHSV((i / PER_RAY) * (256 / RAYS), 120, 255)) : CRGB::White;
        FastLED.show();
        delay(25);
    }
    delay(400);
    FastLED.clear(true);
}

void setup() {
    Serial.begin(115200);
    pinMode(BUTTON_PIN, INPUT_PULLUP);

    FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, NUM_LEDS);
    FastLED.setMaxPowerInVoltsAndMilliamps(5, MAX_MILLIAMPS);
    FastLED.setBrightness(BRIGHTNESS_LEVELS[brightnessIdx]);
    FastLED.clear(true);

    buildPalettes();
    paletteSwitchAt = millis() + random16(60, 120) * 1000UL;   // перша синьо-жовта вставка через 1–2 хв

    if (STARTUP_TEST) startupTest();
    printMode();
}

void loop() {
    handleButton();

    EVERY_N_MILLISECONDS(16) {                       // ~60 кадрів/с
        schedulePalette();
        uint8_t fx = (mode == NUM_EFFECTS) ? autoIdx : mode;
        EFFECTS[fx](millis());
        FastLED.show();
    }

    if (mode == NUM_EFFECTS) {
        EVERY_N_SECONDS(AUTO_SECONDS) {
            autoIdx = (autoIdx + 1) % NUM_EFFECTS;
            FastLED.clear();
        }
    }
}
