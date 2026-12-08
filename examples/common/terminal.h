/** @file terminal.h
 * @brief Cross-platform CelStr terminal backend (Win32 PDCurses / POSIX ANSI VT100
 *        interactive TUI + deterministic headless ASCII frame renderer).
 */
#ifndef CELS_EXAMPLES_TERMINAL_H
#define CELS_EXAMPLES_TERMINAL_H

#include <stdbool.h>
#include <stdint.h>
#include <cels/text/slice.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Configures whether subsequent CelTerminalInit calls may enter interactive TTY mode. */
void CelTerminalConfigure(bool allowInteractive);

/** Returns true when interactive TTY mode is permitted by the active runner configuration. */
bool CelTerminalIsInteractiveConfigured(void);

/** Initializes the terminal display and non-blocking keyboard input when interactive. */
void CelTerminalInit(bool interactive);

/** Restores terminal modes, shows the cursor, and flushes output (safe idempotent no-op). */
void CelTerminalShutdown(void);

/** Begins a new TUI frame (clears/repositions in interactive mode). */
void CelTerminalBeginFrame(void);

/** Finishes a TUI frame and flushes pending terminal output. */
void CelTerminalEndFrame(void);

/** Polls for a single non-blocking key code; returns 0 when no key is available. */
int32_t CelTerminalPollKey(void);

/** Suspends the calling thread for `ms` milliseconds during interactive frame pacing. */
void CelTerminalSleepMs(uint32_t ms);

/** Draws the top border and header banner (`title` on the left, `subtitle` on the right). */
void CelTerminalDrawHeader(CelStr title, CelStr subtitle);

/** Draws a single content row padded cleanly inside the box borders. */
void CelTerminalDrawLine(CelStr text);

/** Draws an empty spacer row inside the box borders. */
void CelTerminalDrawEmptyLine(void);

/** Draws a horizontal section divider across the TUI frame. */
void CelTerminalDrawDivider(void);

/** Draws a 20-cell progress bar with percentage and trailing `suffix` annotation. */
void CelTerminalDrawProgressBar(CelStr label, float current, float max, CelStr suffix);

/** Draws the bottom control-hint footer and closes the TUI box border. */
void CelTerminalDrawFooter(CelStr controls);

#ifdef __cplusplus
}
#endif

#endif /* CELS_EXAMPLES_TERMINAL_H */
