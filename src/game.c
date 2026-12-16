#include "game.h"

int LaneControl_Sample(LaneControl *control, int delta)
{
    enum { MOVE_THRESHOLD = 550, NEUTRAL_THRESHOLD = 300, NEUTRAL_SAMPLES = 2 };
    if (control->latched) {
        if (delta >= -NEUTRAL_THRESHOLD && delta <= NEUTRAL_THRESHOLD) {
            if (++control->neutralSamples == NEUTRAL_SAMPLES)
                control->latched = false;
        } else {
            control->neutralSamples = 0;
        }
        return 0;
    }
    if (delta < -MOVE_THRESHOLD || delta > MOVE_THRESHOLD) {
        control->latched = true;
        control->neutralSamples = 0;
        return delta < 0 ? -1 : 1;
    }
    return 0;
}

static uint32_t Random(GameState *game)
{
    // Unsigned arithmetic makes the sequence independent of the C runtime.
    game->random = 1664525U * game->random + 1013904223U;
    return game->random >> 16;
}

void Game_Init(GameState *game)
{
    *game = (GameState){ .mode = TITLE, .lane = 1, .random = 17321U };
}

void Game_Start(GameState *game, uint32_t now)
{
    uint16_t best = game->best;
    uint32_t seed = game->random ^ now;
    *game = (GameState){
        .mode = PLAYING, .start = now, .nextSpawn = 500,
        .lane = 1, .lives = START_LIVES, .random = seed, .best = best
    };
    for (unsigned i = 0; i < STAR_COUNT; ++i) {
        game->stars[i].x = 12 + Random(game) % (SCREEN_WIDTH - 24);
        game->stars[i].y = FIELD_TOP + Random(game) % (SCREEN_HEIGHT - FIELD_TOP);
    }
}

void Game_Move(GameState *game, int direction)
{
    int lane = game->lane + direction;
    if (game->mode == PLAYING && lane >= 0 && lane < 3)
        game->lane = (uint8_t)lane;
}

bool Game_TogglePause(GameState *game, uint32_t now)
{
    if (game->mode == PLAYING) {
        game->mode = PAUSED;
    } else if (game->mode == PAUSED) {
        // Shift the start tick so time spent paused does not count.
        game->start = now - game->elapsed;
        game->mode = PLAYING;
    } else {
        return false;
    }
    return true;
}

void Game_ReturnHome(GameState *game)
{
    uint16_t best = game->best;
    uint32_t random = game->random;
    Game_Init(game);
    game->best = best;
    game->random = random;
}

static void Spawn(GameState *game, unsigned level)
{
    unsigned lane = Random(game) % 3;
    unsigned count = 1 + (level >= 2 && (Random(game) & 1U));
    for (unsigned i = 0; i < OBSTACLE_COUNT && count; ++i) {
        if (game->obstacles[i].active) continue;
        game->obstacles[i] = (Obstacle){
            .y = FIELD_TOP - BLOCK_HEIGHT, .lane = lane, .active = true
        };
        lane = (lane + 1) % 3;
        --count;
    }
}

void Game_Step(GameState *game, uint32_t now)
{
    if (game->mode != PLAYING) return;
    game->elapsed = now - game->start;
    unsigned level = game->elapsed / 6000U;
    if (level > 4) level = 4;
    if (game->elapsed >= game->nextSpawn && game->elapsed < ROUND_MS) {
        Spawn(game, level);
        game->nextSpawn = game->elapsed + 950U - 85U * level;
    }
    for (unsigned i = 0; i < STAR_COUNT; ++i) {
        Star *star = &game->stars[i];
        star->y += 1 + i % 3;
        if (star->y >= SCREEN_HEIGHT) star->y = FIELD_TOP;
    }
    for (unsigned i = 0; i < OBSTACLE_COUNT; ++i) {
        Obstacle *block = &game->obstacles[i];
        if (!block->active) continue;
        block->y += 3 + level;
        if (block->lane == game->lane && block->y < SHIP_Y + SHIP_HEIGHT &&
            block->y + BLOCK_HEIGHT > SHIP_Y) {
            block->active = false;
            if (game->elapsed >= game->protectedUntil) {
                game->protectedUntil = game->elapsed + 650;
                if (--game->lives == 0) {
                    game->mode = LOSE;
                    break;
                }
            }
        } else if (block->y >= SCREEN_HEIGHT) {
            block->active = false;
            if (++game->score > game->best) game->best = game->score;
        }
    }
    if (game->mode == PLAYING && game->elapsed >= ROUND_MS)
        game->mode = WIN;
}
