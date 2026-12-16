#include "render.h"
#include "MultimodDrivers/multimod_ST7789.h"
#include <string.h>

enum { TILE = 8, COLS = SCREEN_WIDTH / TILE,
       ROWS = (SCREEN_HEIGHT + TILE - 1) / TILE, MAX_RECTS = 512 };
// The lab panel is configured in BGR order.
enum {
    BACK = 0x1841, PANEL = 0x30C3, GRID = 0x4943, STAR = 0x7329,
    CYAN = 0xFFE2, PINK = 0xB8BE, WHITE = 0xF7FF, LIME = 0x57E9
};
typedef struct { uint16_t x, y, w, h, color; } Rect;
typedef struct { Rect rects[MAX_RECTS]; unsigned count; } Scene;
static Scene scenes[2];
static unsigned current;
static bool initialized;
static bool dirty[ROWS][COLS];
static uint16_t pixels[TILE * TILE];

// Fixed 5x7 font. Each column uses bit 0 for the top row.
static const uint8_t font[][5] = {
    {0x7e,0x11,0x11,0x11,0x7e},{0x7f,0x49,0x49,0x49,0x36},
    {0x3e,0x41,0x41,0x41,0x22},{0x7f,0x41,0x41,0x22,0x1c},
    {0x7f,0x49,0x49,0x49,0x41},{0x7f,0x09,0x09,0x09,0x01},
    {0x3e,0x41,0x49,0x49,0x7a},{0x7f,0x08,0x08,0x08,0x7f},
    {0x00,0x41,0x7f,0x41,0x00},{0x20,0x40,0x41,0x3f,0x01},
    {0x7f,0x08,0x14,0x22,0x41},{0x7f,0x40,0x40,0x40,0x40},
    {0x7f,0x02,0x0c,0x02,0x7f},{0x7f,0x04,0x08,0x10,0x7f},
    {0x3e,0x41,0x41,0x41,0x3e},{0x7f,0x09,0x09,0x09,0x06},
    {0x3e,0x41,0x51,0x21,0x5e},{0x7f,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7f,0x01,0x01},
    {0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},
    {0x3f,0x40,0x38,0x40,0x3f},{0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
    {0x3e,0x51,0x49,0x45,0x3e},{0x00,0x42,0x7f,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4b,0x31},
    {0x18,0x14,0x12,0x7f,0x10},{0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1e}
};

static void Box(Scene *scene, int x, int y, int w, int h, uint16_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_WIDTH) w = SCREEN_WIDTH - x;
    if (y + h > SCREEN_HEIGHT) h = SCREEN_HEIGHT - y;
    if (w <= 0 || h <= 0 || scene->count == MAX_RECTS) return;
    scene->rects[scene->count++] = (Rect){x, y, w, h, color};
}

static void Text(Scene *scene, unsigned x, unsigned y, unsigned scale,
                 uint16_t color, const char *text)
{
    for (; *text; ++text, x += 6 * scale) {
        unsigned index;
        if (*text >= 'A' && *text <= 'Z') index = *text - 'A';
        else if (*text >= '0' && *text <= '9') index = 26 + *text - '0';
        else continue;
        for (unsigned col = 0; col < 5; ++col) {
            uint8_t bits = font[index][col];
            unsigned row = 0;
            while (row < 7) {
                if (!(bits & (1U << row))) { ++row; continue; }
                unsigned first = row;
                while (row < 7 && (bits & (1U << row))) ++row;
                Box(scene, x + col * scale, y + first * scale, scale,
                    (row - first) * scale, color);
            }
        }
    }
}

static void Number(Scene *scene, unsigned x, unsigned y, unsigned value, unsigned digits)
{
    char text[5] = {0};
    for (unsigned i = digits; i; --i) {
        text[i - 1] = '0' + value % 10;
        value /= 10;
    }
    // Keep the shape indices for later objects stable when a digit changes.
    for (unsigned i = 0; i < digits; ++i) {
        unsigned end = scene->count + 16;
        const char digit[] = {text[i], 0};
        Text(scene, x + 12 * i, y, 2, WHITE, digit);
        while (scene->count < end && scene->count < MAX_RECTS)
            scene->rects[scene->count++] = (Rect){0};
    }
}

static int LaneX(unsigned lane)
{
    return 48 + (int)lane * 72;
}

static void Ship(Scene *scene, int x, int y, bool flash, unsigned flame)
{

    uint16_t body = flash ? PINK : CYAN;
    Box(scene, x - 2, y, 5, 4, WHITE);
    Box(scene, x - 5, y + 4, 11, 12, body);
    Box(scene, x - 9, y + 9, 19, 10, body);
    Box(scene, x - 14, y + 14, 29, 5, body);
    Box(scene, x - 2, y + 7, 5, 7, BACK);
    Box(scene, x - 5, y + 19, 11, 2, WHITE);
    Box(scene, x - 3, y + 21, 7, flame, PINK);
}

static void BuildScene(Scene *scene, const GameState *game)
{
    scene->count = 0;
    Box(scene, 10, FIELD_TOP, 2, SCREEN_HEIGHT - FIELD_TOP, CYAN);
    Box(scene, 228, FIELD_TOP, 2, SCREEN_HEIGHT - FIELD_TOP, CYAN);
    if (game->mode != PLAYING) {
        for (unsigned i = 0; i < STAR_COUNT * 2; ++i)
            Box(scene, 16 + (i * 47U) % 207, 42 + (i * 67U) % 232, 2, 2, STAR);
        Box(scene, 18, 64, 204, 145, PANEL);
        Box(scene, 18, 64, 204, 2, game->mode == LOSE ? PINK : CYAN);
        Text(scene, 40, 80, 3, CYAN, "NEON RUN");
        if (game->mode == TITLE) {
            Text(scene, 43, 117, 2, WHITE, "DODGE TO WIN");
            Ship(scene, 120, 151, false, 7);
        } else if (game->mode == PAUSED) {
            Text(scene, 50, 112, 4, WHITE, "PAUSED");
            Text(scene, 53, 155, 1, CYAN, "TIME");
            Text(scene, 146, 155, 1, CYAN, "SCORE");
            Number(scene, 53, 170, (ROUND_MS - game->elapsed + 999) / 1000, 2);
            Number(scene, 146, 170, game->score, 3);
            Text(scene, 61, 222, 2, WHITE, "SW2 RESUME");
            Text(scene, 73, 250, 2, CYAN, "SW3 HOME");
            return;
        } else {
            Text(scene, 62, 116, 2, game->mode == WIN ? LIME : PINK,
                 game->mode == WIN ? "YOU WIN" : "GAME OVER");
            Text(scene, 55, 146, 1, WHITE, "SCORE");
            Text(scene, 151, 146, 1, WHITE, "BEST");
            Number(scene, 54, 161, game->score, 3);
            Number(scene, 150, 161, game->best, 3);
        }
        Text(scene, 62, 226, 2, WHITE, "PRESS SW1");
        Text(scene, 42, 255, 1, CYAN, game->mode == TITLE ? "JOY STEER  SW2 PAUSE" : "SW3 HOME");
        return;
    }

    Box(scene, 0, 0, SCREEN_WIDTH, FIELD_TOP, PANEL);
    Box(scene, 0, FIELD_TOP - 2, SCREEN_WIDTH, 2, CYAN);
    Text(scene, 13, 4, 1, CYAN, "SCORE");
    Text(scene, 100, 4, 1, CYAN, "TIME");
    Text(scene, 177, 4, 1, CYAN, "LIVES");
    Number(scene, 13, 15, game->score, 3);
    Number(scene, 100, 15, (ROUND_MS - game->elapsed + 999) / 1000, 2);
    for (unsigned i = 0; i < START_LIVES; ++i)
        Box(scene, 177 + i * 15, 18, 11, 8, i < game->lives ? PINK : GRID);
    Box(scene, 83, FIELD_TOP, 2, SCREEN_HEIGHT - FIELD_TOP, GRID);
    Box(scene, 155, FIELD_TOP, 2, SCREEN_HEIGHT - FIELD_TOP, GRID);
    for (unsigned i = 0; i < STAR_COUNT; ++i)
        Box(scene, game->stars[i].x, game->stars[i].y, 1 + i % 2, 2 + i % 3, STAR);
    for (unsigned i = 0; i < OBSTACLE_COUNT; ++i) {
        const Obstacle *block = &game->obstacles[i];
        unsigned end = scene->count + 2;
        if (block->active && block->y + BLOCK_HEIGHT > FIELD_TOP) {
            int top = block->y < FIELD_TOP ? FIELD_TOP : block->y;
            int left = LaneX(block->lane) - 15;
            Box(scene, left, top, 31, block->y + BLOCK_HEIGHT - top, PINK);
            if (block->y >= FIELD_TOP)
                Box(scene, left + 4, top + 3, 23, 2, WHITE);
        }
        while (scene->count < end && scene->count < MAX_RECTS)
            scene->rects[scene->count++] = (Rect){0};
    }
    bool flash = game->elapsed < game->protectedUntil && (game->elapsed / 80) % 2;
    Ship(scene, LaneX(game->lane), SHIP_Y, flash, 3 + (game->elapsed / 50) % 5);
}

static void Mark(const Rect *r)
{
    if (!r->w || !r->h) return;
    for (unsigned row = r->y / TILE; row <= (r->y + r->h - 1U) / TILE; ++row)
        for (unsigned col = r->x / TILE; col <= (r->x + r->w - 1U) / TILE; ++col)
            dirty[row][col] = true;
}

static void DrawTile(const Scene *scene, unsigned x, unsigned y)
{
    unsigned height = SCREEN_HEIGHT - y < TILE ? SCREEN_HEIGHT - y : TILE;
    for (unsigned i = 0; i < TILE * height; ++i) pixels[i] = BACK;
    for (unsigned i = 0; i < scene->count; ++i) {
        const Rect *r = &scene->rects[i];
        if (r->x >= x + TILE || r->y >= y + height ||
            r->x + r->w <= x || r->y + r->h <= y || !r->w || !r->h)
            continue;
        unsigned left = r->x > x ? r->x : x;
        unsigned top = r->y > y ? r->y : y;
        unsigned right = r->x + r->w < x + TILE ? r->x + r->w : x + TILE;
        unsigned bottom = r->y + r->h < y + height ? r->y + r->h : y + height;
        for (unsigned py = top; left < right && py < bottom; ++py)
            for (unsigned px = left; px < right; ++px)
                pixels[(py - y) * TILE + px - x] = r->color;
    }
    ST7789_Blit(x, y, TILE, height, pixels);
}

bool Render_Draw(const GameState *game)
{
    Scene *scene = &scenes[current], *previous = &scenes[current ^ 1U];
    BuildScene(scene, game);
    memset(dirty, !initialized, sizeof dirty);
    for (unsigned i = 0; i < scene->count || i < previous->count; ++i) {
        if (i < scene->count && i < previous->count &&
            memcmp(&scene->rects[i], &previous->rects[i], sizeof(Rect)) == 0)
            continue;
        if (i < scene->count) Mark(&scene->rects[i]);
        if (i < previous->count) Mark(&previous->rects[i]);
    }
    bool changed = false;
    for (unsigned row = 0; row < ROWS; ++row)
        for (unsigned col = 0; col < COLS; ++col)
            if (dirty[row][col]) {
                DrawTile(scene, col * TILE, row * TILE);
                changed = true;
            }
    current ^= 1U;
    initialized = true;
    return changed;
}
