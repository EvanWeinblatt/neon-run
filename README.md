# Neon Run

A lane-based survival game for the TI TM4C123GH6PM LaunchPad and MultiMod board, built as my Microprocessor Applications II final project.

**Original project dates.** Proposed November 2, 2026. The final presentation and archived CCS source are dated December 7, 2026.

- A 10 ms input task samples the joystick and handles debounced button events. A timestamped FIFO carries input to the game task.
- The game task advances movement, scoring, collisions, and round state. Semaphores and short critical sections coordinate access to shared state.
- The display task renders from a snapshot and sends changed tiles to the ST7789 TFT over SPI. UART diagnostics report timing and peripheral errors.

Move left or right with the joystick and return to center before moving again. SW1 starts or restarts the game, SW2 pauses or resumes, and SW3 returns to the title screen. Survive for 30 seconds with a life remaining.

## Source

| File | Role |
| --- | --- |
| [main.c](src/main.c) | Board setup, task scheduling, input handling, and diagnostics |
| [game.c](src/game.c) | Game state, lane control, obstacles, collisions, and scoring |
| [render.c](src/render.c) | LCD rendering and changed-tile updates |

The original hardware build used Code Composer Studio, TI Arm Clang 5.1.1 LTS, and TivaWare 2.2.0.295. This portfolio snapshot contains the application source. The hardware build also requires the course G8RTOS kernel and MultiMod drivers, TivaWare, and the board startup and linker files.
