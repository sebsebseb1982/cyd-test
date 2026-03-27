/**
 * Game of Life - ESP32-2432S028 (CYD)
 *
 * Conway's Game of Life on a 320x240 TFT with XPT2046 touch.
 * Touch the screen to add/toggle cells.
 * Button: long-touch bottom-right corner to clear, bottom-left to pause/resume.
 */

#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

// --------------- Display ---------------
TFT_eSPI tft = TFT_eSPI();

// --------------- Touch -----------------
SPIClass touchSPI(VSPI);
XPT2046_Touchscreen ts(TOUCH_CS, TOUCH_IRQ);

// --------------- Game of Life ----------
// Cell size in pixels (4x4 gives 80x60 grid on 320x240)
static const uint8_t CELL_SIZE = 4;
static const uint16_t GRID_W   = 320 / CELL_SIZE; // 80
static const uint16_t GRID_H   = 240 / CELL_SIZE; // 60

// Double-buffered grids
static uint8_t gridA[GRID_H][GRID_W];
static uint8_t gridB[GRID_H][GRID_W];
static uint8_t (*current)[GRID_W] = gridA;
static uint8_t (*next)[GRID_W]    = gridB;

// --------------- State -----------------
static bool paused       = false;
static bool needFullDraw = true;
static unsigned long lastStepMs  = 0;
static const unsigned long STEP_INTERVAL_MS = 100;

// --------------- UI zones (pixel coords) ---------------
static const uint16_t BTN_SIZE = 40; // corner button zone size

// --------------- Colors ----------------
static const uint16_t COL_ALIVE = TFT_GREEN;
static const uint16_t COL_DEAD  = TFT_BLACK;
static const uint16_t COL_GRID  = 0x18E3; // very dark grey grid lines

// --------------- Touch calibration -----
// Raw touch range for the CYD – adjust if your unit differs
static const uint16_t TS_MINX = 300,  TS_MAXX = 3900;
static const uint16_t TS_MINY = 300,  TS_MAXY = 3900;

// ======================================================
// Helpers
// ======================================================

void clearGrid() {
    memset(gridA, 0, sizeof(gridA));
    memset(gridB, 0, sizeof(gridB));
    needFullDraw = true;
}

void seedRandom(uint16_t density = 25) {
    clearGrid();
    for (uint16_t y = 0; y < GRID_H; y++)
        for (uint16_t x = 0; x < GRID_W; x++)
            current[y][x] = (random(100) < density) ? 1 : 0;
    needFullDraw = true;
}

/** Count live neighbours with wrapping edges (toroidal). */
inline uint8_t countNeighbours(uint16_t cx, uint16_t cy) {
    uint8_t n = 0;
    for (int8_t dy = -1; dy <= 1; dy++) {
        for (int8_t dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            uint16_t nx = (cx + dx + GRID_W) % GRID_W;
            uint16_t ny = (cy + dy + GRID_H) % GRID_H;
            n += current[ny][nx];
        }
    }
    return n;
}

void stepSimulation() {
    for (uint16_t y = 0; y < GRID_H; y++) {
        for (uint16_t x = 0; x < GRID_W; x++) {
            uint8_t nb = countNeighbours(x, y);
            if (current[y][x]) {
                next[y][x] = (nb == 2 || nb == 3) ? 1 : 0;
            } else {
                next[y][x] = (nb == 3) ? 1 : 0;
            }
        }
    }
    // Swap buffers
    uint8_t (*tmp)[GRID_W] = current;
    current = next;
    next = tmp;
}

// ======================================================
// Drawing
// ======================================================

void drawCell(uint16_t gx, uint16_t gy, bool alive) {
    uint16_t px = gx * CELL_SIZE;
    uint16_t py = gy * CELL_SIZE;
    tft.fillRect(px, py, CELL_SIZE, CELL_SIZE, alive ? COL_ALIVE : COL_DEAD);
}

void drawFullGrid() {
    tft.fillScreen(COL_DEAD);
    for (uint16_t y = 0; y < GRID_H; y++)
        for (uint16_t x = 0; x < GRID_W; x++)
            if (current[y][x])
                drawCell(x, y, true);
    needFullDraw = false;
}

void drawDiff() {
    // Only redraw cells that changed between current and next (already swapped)
    for (uint16_t y = 0; y < GRID_H; y++)
        for (uint16_t x = 0; x < GRID_W; x++)
            if (current[y][x] != next[y][x])
                drawCell(x, y, current[y][x]);
}

void drawStatusBar() {
    // Small pause indicator in the top-left corner
    if (paused) {
        tft.fillRect(0, 0, 50, 12, TFT_NAVY);
        tft.setTextColor(TFT_WHITE, TFT_NAVY);
        tft.setTextSize(1);
        tft.setCursor(4, 2);
        tft.print("PAUSE");
    } else {
        // Restore cells that were under the indicator
        for (uint16_t y = 0; y < 12 / CELL_SIZE + 1; y++)
            for (uint16_t x = 0; x < 50 / CELL_SIZE + 1; x++)
                if (x < GRID_W && y < GRID_H)
                    drawCell(x, y, current[y][x]);
    }
}

// ======================================================
// Touch handling
// ======================================================

bool mapTouch(uint16_t &sx, uint16_t &sy) {
    if (!ts.touched()) return false;

    TS_Point p = ts.getPoint();
    if (p.z < 300) return false;

    // Map raw touch to screen pixels (landscape, connector on left)
    sx = map(p.x, TS_MINX, TS_MAXX, 0, 319);
    sy = map(p.y, TS_MINY, TS_MAXY, 0, 239);

    // Clamp
    if (sx >= 320) sx = 319;
    if (sy >= 240) sy = 239;

    return true;
}

void handleTouch() {
    uint16_t sx, sy;
    if (!mapTouch(sx, sy)) return;

    // --- Bottom-right corner: CLEAR + random seed ---
    if (sx > 320 - BTN_SIZE && sy > 240 - BTN_SIZE) {
        seedRandom(25);
        drawFullGrid();
        drawStatusBar();
        delay(300); // debounce
        return;
    }

    // --- Bottom-left corner: PAUSE / RESUME ---
    if (sx < BTN_SIZE && sy > 240 - BTN_SIZE) {
        paused = !paused;
        drawStatusBar();
        delay(300);
        return;
    }

    // --- Normal area: toggle / add cells ---
    uint16_t gx = sx / CELL_SIZE;
    uint16_t gy = sy / CELL_SIZE;
    if (gx < GRID_W && gy < GRID_H) {
        // Draw a small cluster (3x3) around the touch point for easier interaction
        for (int8_t dy = -1; dy <= 1; dy++) {
            for (int8_t dx = -1; dx <= 1; dx++) {
                uint16_t nx = (gx + dx + GRID_W) % GRID_W;
                uint16_t ny = (gy + dy + GRID_H) % GRID_H;
                current[ny][nx] = 1;
                drawCell(nx, ny, true);
            }
        }
    }
}

// ======================================================
// Setup & Loop
// ======================================================

void setup() {
    Serial.begin(115200);
    Serial.println("Game of Life - CYD");

    // Backlight
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);

    // TFT init
    tft.init();
    tft.setRotation(1); // landscape, USB connector on left
    tft.fillScreen(TFT_BLACK);

    // Touch init on dedicated SPI bus
    touchSPI.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
    ts.begin(touchSPI);
    ts.setRotation(1);

    // Welcome screen
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(40, 80);
    tft.println("Game of Life");
    tft.setTextSize(1);
    tft.setCursor(40, 120);
    tft.println("Touch to add cells");
    tft.setCursor(40, 135);
    tft.println("Bottom-left : Pause/Resume");
    tft.setCursor(40, 150);
    tft.println("Bottom-right: Reset random");
    delay(2500);

    // Seed and start
    randomSeed(analogRead(34));
    seedRandom(25);
}

void loop() {
    handleTouch();

    unsigned long now = millis();

    if (!paused && (now - lastStepMs >= STEP_INTERVAL_MS)) {
        lastStepMs = now;

        if (needFullDraw) {
            drawFullGrid();
        }

        // Keep a copy of old state in 'next' for diff drawing
        memcpy(next, current, sizeof(gridA));
        stepSimulation();
        // Now 'current' has the new state, 'next' has the old state
        drawDiff();
    }

    if (needFullDraw) {
        drawFullGrid();
        drawStatusBar();
    }
}
