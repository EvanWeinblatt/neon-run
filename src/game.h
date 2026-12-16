#ifndef NEON_GAME_H
#define NEON_GAME_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SCREEN_WIDTH = 240, SCREEN_HEIGHT = 280, FIELD_TOP = 36,
    SHIP_Y = 246, SHIP_HEIGHT = 19, BLOCK_HEIGHT = 14,
    OBSTACLE_COUNT = 8, STAR_COUNT = 16, GAME_STEP_MS = 20,
    ROUND_MS = 30000, START_LIVES = 3
};
typedef enum { TITLE, PLAYING, WIN, LOSE, PAUSED } Mode;
typedef struct { int16_t y; uint8_t lane; bool active; } Obstacle;
typedef struct { uint8_t x; uint16_t y; } Star;
typedef struct { bool latched; uint8_t neutralSamples; } LaneControl;
typedef struct {
    Mode mode;
    uint32_t start, elapsed, protectedUntil, nextSpawn, random;
    uint16_t score, best;
    uint8_t lane, lives;
    Obstacle obstacles[OBSTACLE_COUNT];
    Star stars[STAR_COUNT];
} GameState;

void Game_Init(GameState *game);
void Game_Start(GameState *game, uint32_t now);
bool Game_TogglePause(GameState *game, uint32_t now);
void Game_ReturnHome(GameState *game);
void Game_Move(GameState *game, int direction);
void Game_Step(GameState *game, uint32_t now);
int LaneControl_Sample(LaneControl *control, int delta);

#endif
