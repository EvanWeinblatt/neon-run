#include "game.h"
#include "render.h"
#include "G8RTOS/G8RTOS.h"
#include "G8RTOS/G8RTOS_CriticalSection.h"
#include "MultimodDrivers/multimod.h"
#include "inc/hw_ints.h"
#include "driverlib/fpu.h"
#include "driverlib/sysctl.h"
#include "uartstdio.h"

enum {
    INPUT_FIFO = 0, INPUT_MS = 10, FRAME_MS = 50,
    SAMPLE_TIME_MASK = 0xFFFFFF, BUTTON_MASK = SW1 | SW2 | SW3,
    BUTTON_SHIFT = 1, TIMESTAMP_SHIFT = 5
};
static GameState game;
static semaphore_t stateLock;
static uint16_t joystickCenter;
static volatile bool buttonEdge;
static volatile uint8_t pendingButtons;

// Inspect these in CCS or use the periodic UART report at 115200 baud.
volatile uint32_t inputSamples, inputLosses, gameSteps, gameMisses;
volatile uint32_t framesDrawn, frameMisses, maxDrawMs;
volatile int32_t bootStatus;

static void SleepUntil(uint32_t *deadline, uint32_t period)
{
    *deadline += period;
    int32_t remaining = (int32_t)(*deadline - SystemTime);
    if (remaining <= 0) {
        *deadline = SystemTime + period;
        remaining = period;
    }
    G8RTOS_Sleep((uint32_t)remaining);
}

static void ButtonISR(void)
{
    GPIOIntClear(BUTTONS_INT_GPIO_BASE, BUTTONS_INT_PIN);
    buttonEdge = true;
}

static void SampleButtons(void)
{
    static uint8_t candidates, pressed;
    static unsigned samples[3], fallback;
    int32_t key = StartCriticalSection();
    bool edge = buttonEdge;
    buttonEdge = false;
    EndCriticalSection(key);
    // Read both PCA9555 banks to release INT. Slow polling covers a missed edge.
    if (!edge && !pressed && !candidates && ++fallback < 10) return;
    fallback = 0;
    uint32_t errors = g_buttonsErrors;
    uint8_t reading = MultimodButtons_Get() & BUTTON_MASK;
    if (g_buttonsErrors != errors) return;
    uint8_t events = 0;
    for (unsigned i = 0; i < 3; ++i) {
        uint8_t bit = SW1 << i;
        if ((reading ^ candidates) & bit) {
            candidates ^= bit;
            samples[i] = 1;
        } else if (samples[i] < 3 && ++samples[i] == 3 && ((pressed ^ candidates) & bit)) {
            pressed ^= bit;
            events |= pressed & bit;
        }
    }
    if (events) {
        key = StartCriticalSection();
        pendingButtons |= events;
        EndCriticalSection(key);
    }
}

static void InputTask(void)
{
    uint32_t deadline = SystemTime;
    LaneControl control = {0};
    for (;;) {
        SampleButtons();
        uint32_t errors = g_joystickErrors;
        int delta = (int)JOYSTICK_GetX() - joystickCenter;
        int direction = g_joystickErrors == errors ? LaneControl_Sample(&control, delta) : 0;
        uint32_t now = SystemTime;
        unsigned move = direction < 0 ? 1U : direction > 0 ? 2U : 0U;
        uint32_t message = ((now & SAMPLE_TIME_MASK) << TIMESTAMP_SHIFT) |
                           ((uint32_t)pendingButtons << BUTTON_SHIFT) | move;
        if (G8RTOS_WriteFIFO(INPUT_FIFO, message) != FIFO_OK) ++inputLosses;
        ++inputSamples;
        SleepUntil(&deadline, INPUT_MS);
    }
}

static void GameTask(void)
{
    uint32_t nextStep = 0, inputSince = 0;
    for (;;) {
        uint32_t message = (uint32_t)G8RTOS_ReadFIFO(INPUT_FIFO);
        uint32_t now = SystemTime;
        uint32_t sampleAge = (now - (message >> TIMESTAMP_SHIFT)) & SAMPLE_TIME_MASK;
        G8RTOS_WaitSemaphore(&stateLock);
        // Keep press edges through FIFO overwrites and consume each bit once.
        int32_t key = StartCriticalSection();
        uint8_t events = (message >> BUTTON_SHIFT) & BUTTON_MASK & pendingButtons;
        pendingButtons &= (uint8_t)~events;
        EndCriticalSection(key);
        if (events & SW3) {
            Game_ReturnHome(&game);
        } else if (events & SW1) {
            Game_Start(&game, now);
            inputSince = now;
            nextStep = now + GAME_STEP_MS;
        } else if ((events & SW2) && Game_TogglePause(&game, now)) {
            inputSince = now;
            nextStep = now + GAME_STEP_MS;
        } else if (game.mode == PLAYING) {
            if (sampleAge <= 100 && sampleAge <= now - inputSince) {
                unsigned move = message & 3U;
                if (move) Game_Move(&game, move == 1 ? -1 : 1);
            }
            // Run up to four overdue steps before skipping to the current tick.
            unsigned steps = 0;
            while (game.mode == PLAYING && (int32_t)(now - nextStep) >= 0 && steps < 4) {
                Game_Step(&game, nextStep);
                nextStep += GAME_STEP_MS;
                ++gameSteps;
                ++steps;
            }
            if (game.mode == PLAYING && (int32_t)(now - nextStep) >= 0) {
                gameMisses += (now - nextStep) / GAME_STEP_MS + 1;
                Game_Step(&game, now);
                ++gameSteps;
                nextStep = now + GAME_STEP_MS;
            }
        }
        G8RTOS_SignalSemaphore(&stateLock);
    }
}

static void DisplayTask(void)
{
    uint32_t deadline = SystemTime;
    Mode previousMode = TITLE;
    for (;;) {
        GameState snapshot;
        G8RTOS_WaitSemaphore(&stateLock);
        snapshot = game;
        G8RTOS_SignalSemaphore(&stateLock);
        uint32_t start = SystemTime;
        if (Render_Draw(&snapshot)) {
            ++framesDrawn;
            uint32_t duration = SystemTime - start;
            // Full-screen transitions are tracked by the frame count. Measure
            // the animation budget separately during steady gameplay.
            if (snapshot.mode == PLAYING && previousMode == PLAYING) {
                if (duration > maxDrawMs) maxDrawMs = duration;
                if (duration >= FRAME_MS) ++frameMisses;
            }
        }
        previousMode = snapshot.mode;
        SleepUntil(&deadline, FRAME_MS);
    }
}

static void ReportTask(void)
{
    uint32_t deadline = SystemTime;
    uint32_t lastSamples = 0, lastSteps = 0, lastFrames = 0;
    for (;;) {
        SleepUntil(&deadline, 1000);
        uint32_t samples = inputSamples, steps = gameSteps, frames = framesDrawn;
        G8RTOS_WaitSemaphore(&stateLock);
        unsigned mode = game.mode, lane = game.lane, lives = game.lives, score = game.score;
        uint32_t elapsed = game.elapsed;
        G8RTOS_SignalSemaphore(&stateLock);
        UARTprintf("in=%u game=%u lcd=%u fifoLost=%u simMiss=%u lcdSlow=%u lcdMaxMs=%u adcErr=%u btnErr=%u mode=%u lane=%u lives=%u score=%u ms=%u\n",
                   samples - lastSamples, steps - lastSteps, frames - lastFrames,
                   inputLosses, gameMisses, frameMisses, maxDrawMs,
                   g_joystickErrors, g_buttonsErrors, mode, lane, lives, score, elapsed);
        lastSamples = samples;
        lastSteps = steps;
        lastFrames = frames;
    }
}

static void IdleTask(void)
{
    for (;;) __asm volatile("wfi");
}

static void Check(int32_t status)
{
    if (status == 0) return;
    bootStatus = status;
    UARTprintf("Neon Run startup error %d\n", status);
    IdleTask();
}

int main(void)
{
    SysCtlClockSet(SYSCTL_SYSDIV_5 | SYSCTL_USE_PLL | SYSCTL_OSC_MAIN | SYSCTL_XTAL_16MHZ);
    FPUEnable();
    FPULazyStackingEnable();
    G8RTOS_Init();
    UART_Init();
    ST7789_Init();
    JOYSTICK_Init();
    uint32_t sum = 0;
    for (unsigned i = 0; i < 16; ++i) sum += JOYSTICK_GetX();
    joystickCenter = sum / 16;
    MultimodButtons_Init();
    Game_Init(&game);
    G8RTOS_InitSemaphore(&stateLock, 1);
    Check(G8RTOS_InitFIFO(INPUT_FIFO));
    Check(G8RTOS_AddThread(GameTask, 10, "game"));
    Check(G8RTOS_AddThread(InputTask, 20, "input"));
    Check(G8RTOS_AddThread(DisplayTask, 30, "display"));
    Check(G8RTOS_AddThread(ReportTask, 50, "report"));
    Check(G8RTOS_AddThread(IdleTask, 255, "idle"));
    Check(G8RTOS_Add_APeriodicEvent(ButtonISR, 3, INT_GPIOE));
    UARTprintf("\nNeon Run | SW1 start/restart | SW2 pause/resume | SW3 home | joystick center=%u\n",
               joystickCenter);
    Check(G8RTOS_Launch());
    IdleTask();
}
