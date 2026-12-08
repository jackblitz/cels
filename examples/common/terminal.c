/** @file terminal.c
 * @brief Zero-dependency POSIX ANSI VT100 + Win32 PDCurses terminal implementation
 *        with deterministic plain-ASCII stdout output in headless mode.
 */
#ifndef _WIN32
    #ifndef _POSIX_C_SOURCE
        #define _POSIX_C_SOURCE 200809L
    #endif
#endif

#include "terminal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <conio.h>
    #ifdef MOUSE_MOVED
        #undef MOUSE_MOVED
    #endif
    #include <curses.h>
#else
    #include <sys/select.h>
    #include <termios.h>
    #include <time.h>
    #include <unistd.h>
#endif

#define CEL_TUI_INNER_COLS 60u

static bool s_allowInteractive = true;
static bool s_liveInteractive  = false;
static bool s_atexitRegistered = false;

#ifdef _WIN32
static int s_currRow = 0;
#else
static struct termios s_origTermios;
static bool           s_termiosSaved = false;
#endif

static void CopyClampedText(char *dst, size_t maxCols, CelStr src) {
    size_t outLen = 0u;
    if (src.data != NULL && src.length > 0u) {
        const size_t limit = (src.length < maxCols) ? src.length : maxCols;
        for (size_t i = 0u; i < limit; ++i) {
            const unsigned char ch = (unsigned char)src.data[i];
            dst[outLen++] = (ch >= 32u && ch < 127u) ? (char)ch : ' ';
        }
    }
    dst[outLen] = '\0';
}

void CelTerminalConfigure(bool allowInteractive) { s_allowInteractive = allowInteractive; }
bool CelTerminalIsInteractiveConfigured(void)    { return s_allowInteractive; }

void CelTerminalShutdown(void) {
#ifdef _WIN32
    if (s_liveInteractive) {
        curs_set(1);
        endwin();
        s_liveInteractive = false;
    }
#else
    if (s_termiosSaved) {
        (void)tcsetattr(STDIN_FILENO, TCSANOW, &s_origTermios);
        s_termiosSaved = false;
    }
    if (s_liveInteractive) {
        fputs("\033[0m\033[?25h\n", stdout);
        fflush(stdout);
        s_liveInteractive = false;
    }
#endif
}

void CelTerminalInit(bool interactive) {
    if (!interactive || !s_allowInteractive || s_liveInteractive) {
        return;
    }
#ifdef _WIN32
    {
        const HANDLE hIn  = GetStdHandle(STD_INPUT_HANDLE);
        const HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hIn == INVALID_HANDLE_VALUE || hOut == INVALID_HANDLE_VALUE ||
            GetFileType(hIn) != FILE_TYPE_CHAR || GetFileType(hOut) != FILE_TYPE_CHAR) {
            return;
        }
        if (initscr() != NULL) {
            s_liveInteractive = true;
            s_currRow         = 0;
            cbreak();
            noecho();
            nodelay(stdscr, TRUE);
            keypad(stdscr, TRUE);
            curs_set(0);
            if (has_colors()) {
                start_color();
                use_default_colors();
                init_pair(1, COLOR_CYAN, -1);
                init_pair(2, COLOR_GREEN, -1);
                init_pair(3, COLOR_YELLOW, -1);
                init_pair(4, COLOR_WHITE, -1);
                init_pair(5, COLOR_MAGENTA, -1);
            }
            if (!s_atexitRegistered) {
                (void)atexit(CelTerminalShutdown);
                s_atexitRegistered = true;
            }
        }
    }
#else
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        return;
    }
    if (tcgetattr(STDIN_FILENO, &s_origTermios) == 0) {
        struct termios raw = s_origTermios;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        raw.c_cc[VMIN]  = 0;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
            s_termiosSaved = true;
        }
    }
    s_liveInteractive = true;
    if (!s_atexitRegistered) {
        (void)atexit(CelTerminalShutdown);
        s_atexitRegistered = true;
    }
    fputs("\033[?25l\033[2J\033[H", stdout);
    fflush(stdout);
#endif
}

void CelTerminalBeginFrame(void) {
#ifdef _WIN32
    if (s_liveInteractive) {
        erase();
        s_currRow = 0;
    }
#else
    if (s_liveInteractive) {
        fputs("\033[H", stdout);
    }
#endif
}

void CelTerminalEndFrame(void) {
#ifdef _WIN32
    if (s_liveInteractive) {
        refresh();
        return;
    }
#else
    if (s_liveInteractive) {
        fputs("\033[0m\033[J", stdout);
    }
#endif
    fflush(stdout);
}

static void DrawHorizontalBorder(const char *ansiEdge) {
    (void)ansiEdge;
#ifdef _WIN32
    if (s_liveInteractive) {
        wattron(stdscr, COLOR_PAIR(1));
        mvwprintw(stdscr, s_currRow++, 0, "+--------------------------------------------------------------+");
        wattroff(stdscr, COLOR_PAIR(1));
        return;
    }
#else
    if (s_liveInteractive) {
        printf("\033[1;36m%s\033[0m\033[K\n", ansiEdge);
        return;
    }
#endif
    puts("+--------------------------------------------------------------+");
}

void CelTerminalDrawDivider(void) {
    DrawHorizontalBorder("├──────────────────────────────────────────────────────────────┤");
}

void CelTerminalDrawHeader(CelStr title, CelStr subtitle) {
    char titleBuf[43];
    char subBuf[18];
    CopyClampedText(titleBuf, 42u, title);
    CopyClampedText(subBuf, 17u, subtitle);
#ifdef _WIN32
    if (s_liveInteractive) {
        CelTerminalDrawDivider();
        wattron(stdscr, COLOR_PAIR(1) | A_BOLD);
        mvwprintw(stdscr, s_currRow++, 0, "| %-42.42s %17.17s |", titleBuf, subBuf);
        wattroff(stdscr, COLOR_PAIR(1) | A_BOLD);
        CelTerminalDrawDivider();
        return;
    }
#else
    if (s_liveInteractive) {
        DrawHorizontalBorder("┌──────────────────────────────────────────────────────────────┐");
        printf("\033[1;36m│ %-42.42s %17.17s │\033[0m\033[K\n", titleBuf, subBuf);
        CelTerminalDrawDivider();
        return;
    }
#endif
    puts("+--------------------------------------------------------------+");
    printf("| %-42.42s %17.17s |\n", titleBuf, subBuf);
    puts("+--------------------------------------------------------------+");
}

static void DrawStyledRow(const char *content60, int winColorPair, const char *ansiStyle) {
    (void)winColorPair;
    (void)ansiStyle;
#ifdef _WIN32
    if (s_liveInteractive) {
        wattron(stdscr, COLOR_PAIR(1));
        mvwprintw(stdscr, s_currRow, 0, "| ");
        wattroff(stdscr, COLOR_PAIR(1));
        wattron(stdscr, COLOR_PAIR(winColorPair));
        mvwprintw(stdscr, s_currRow, 2, "%-60.60s", content60);
        wattroff(stdscr, COLOR_PAIR(winColorPair));
        wattron(stdscr, COLOR_PAIR(1));
        mvwprintw(stdscr, s_currRow++, 62, " |");
        wattroff(stdscr, COLOR_PAIR(1));
        return;
    }
#else
    if (s_liveInteractive) {
        printf("\033[1;36m│\033[0m %s%-60.60s\033[0m \033[1;36m│\033[0m\033[K\n", ansiStyle, content60);
        return;
    }
#endif
    printf("| %-60.60s |\n", content60);
}

void CelTerminalDrawLine(CelStr text) {
    char rowBuf[CEL_TUI_INNER_COLS + 1u];
    CopyClampedText(rowBuf, CEL_TUI_INNER_COLS, text);
    DrawStyledRow(rowBuf, 4, "\033[0;37m");
}

void CelTerminalDrawEmptyLine(void) { DrawStyledRow("", 4, "\033[0;37m"); }

void CelTerminalDrawProgressBar(CelStr label, float current, float max, CelStr suffix) {
    char labelBuf[16];
    char suffixBuf[22];
    char bar[21];
    char lineBuf[96];

    CopyClampedText(labelBuf, 15u, (label.length > 0u) ? label : CelStr("Progress"));
    CopyClampedText(suffixBuf, 21u, suffix);

    int32_t pct = (max > 0.0f) ? (int32_t)((current / max) * 100.0f + 0.5f) : 0;
    pct = (pct < 0) ? 0 : ((pct > 100) ? 100 : pct);
    for (int32_t i = 0; i < 20; ++i) {
        bar[i] = (i < (pct / 5)) ? '#' : '.';
    }
    bar[20] = '\0';

    if (suffixBuf[0] != '\0') {
        (void)snprintf(lineBuf, sizeof(lineBuf), "%s: [%s] %3d%% %s", labelBuf, bar, (int)pct, suffixBuf);
    } else {
        (void)snprintf(lineBuf, sizeof(lineBuf), "%s: [%s] %3d%%", labelBuf, bar, (int)pct);
    }
    lineBuf[CEL_TUI_INNER_COLS] = '\0';
    DrawStyledRow(lineBuf, (pct >= 50) ? 2 : 3, (pct >= 50) ? "\033[1;32m" : "\033[1;33m");
}

void CelTerminalDrawFooter(CelStr controls) {
    char ctrlBuf[CEL_TUI_INNER_COLS + 1u];
    CopyClampedText(ctrlBuf, CEL_TUI_INNER_COLS, controls);
    CelTerminalDrawDivider();
    DrawStyledRow(ctrlBuf, 5, "\033[1;35m");
    DrawHorizontalBorder("└──────────────────────────────────────────────────────────────┘");
}

int32_t CelTerminalPollKey(void) {
    if (!s_liveInteractive) {
        return 0;
    }
#ifdef _WIN32
    {
        const int ch = getch();
        return (ch == ERR) ? 0 : (int32_t)ch;
    }
#else
    {
        fd_set         rfds;
        struct timeval tv = { 0, 0 };
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv) > 0) {
            unsigned char ch = 0u;
            if (read(STDIN_FILENO, &ch, 1u) == 1) {
                return (int32_t)ch;
            }
        }
        return 0;
    }
#endif
}

void CelTerminalSleepMs(uint32_t ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };
    (void)nanosleep(&ts, NULL);
#endif
}
