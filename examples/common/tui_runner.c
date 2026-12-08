/** @file tui_runner.c
 * @brief Implementation of CelTuiRun (CLI parser, headless deterministic stepper,
 *        synthetic CelKeySignal injection, and 60 FPS interactive TUI loop).
 */
#include "tui_runner.h"
#include "common_events.h"
#include "terminal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CEL_TUI_MAX_INJECTED_KEYS 64u
#define CEL_TUI_FIXED_DT_MS       16.0f

typedef struct CelTuiCliArgs {
    uint32_t targetFrames;
    uint32_t keyCount;
    int32_t  keys[CEL_TUI_MAX_INJECTED_KEYS];
    bool     headless;
    bool     showHelp;
} CelTuiCliArgs;

static bool PushInjectedKey(CelTuiCliArgs *outArgs, int32_t ch) {
    if (outArgs->keyCount >= CEL_TUI_MAX_INJECTED_KEYS) {
        fprintf(stderr, "CelTuiRun: exceeded maximum --key count (%u)\n",
                (unsigned)CEL_TUI_MAX_INJECTED_KEYS);
        return false;
    }
    outArgs->keys[outArgs->keyCount++] = ch;
    return true;
}

static bool ParseTuiCliArgs(int argc, char **argv, CelTuiCliArgs *outArgs) {
    memset(outArgs, 0, sizeof(*outArgs));
    for (int i = 1; i < argc; ++i) {
        const char *const arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            outArgs->showHelp = true;
            return true;
        }
        if (strcmp(arg, "--once") == 0) {
            outArgs->headless     = true;
            outArgs->targetFrames = 1u;
        } else if (strcmp(arg, "--frames") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "CelTuiRun: --frames requires a positive integer\n");
                return false;
            }
            char *endPtr = NULL;
            errno = 0;
            const unsigned long n = strtoul(argv[++i], &endPtr, 10);
            if (errno != 0 || endPtr == NULL || *endPtr != '\0' || n == 0UL || n > 100000UL) {
                fprintf(stderr, "CelTuiRun: invalid --frames value '%s'\n", argv[i]);
                return false;
            }
            outArgs->headless     = true;
            outArgs->targetFrames = (uint32_t)n;
        } else if (strcmp(arg, "--key") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0' ||
                !PushInjectedKey(outArgs, (int32_t)(unsigned char)argv[++i][0])) {
                fprintf(stderr, "CelTuiRun: invalid --key argument\n");
                return false;
            }
        } else if (strcmp(arg, "--keys") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "CelTuiRun: --keys requires a character sequence\n");
                return false;
            }
            for (const char *s = argv[++i]; *s != '\0'; ++s) {
                if (!PushInjectedKey(outArgs, (int32_t)(unsigned char)*s)) {
                    return false;
                }
            }
        } else {
            fprintf(stderr, "CelTuiRun: unrecognized argument '%s'\n", arg);
            return false;
        }
    }
    if (outArgs->keyCount > 0u && !outArgs->headless) {
        outArgs->headless     = true;
        outArgs->targetFrames = outArgs->keyCount + 1u;
    }
    return true;
}

static void EmitSyntheticKey(CelEngine *engine, CelSession *mainSession, int32_t key) {
    const CelKeySignal sig = CelInit(CelKeySignal, .key = key);
    (void)CelEventEmitSignal(mainSession, CEL_TYPE_ID(CelKeySignal), &sig, sizeof(sig));
    if (key == 'q' || key == 'Q') {
        Cel.Engine.requestQuit(engine);
    }
}

int CelTuiRun(int argc, char **argv, CelTuiAppConfig config) {
    CelTuiCliArgs cli;
    if (!ParseTuiCliArgs(argc, argv, &cli)) {
        return 2;
    }
    if (cli.showHelp) {
        printf("Usage: %s [--once] [--frames <N>] [--key <ch>] [--keys <seq>]\n",
               (argc > 0 && argv[0] != NULL) ? argv[0] : "cel_example");
        return 0;
    }
    if (config.rootFn == NULL) {
        fprintf(stderr, "CelTuiRun: config.rootFn must not be NULL\n");
        return 1;
    }

    CelTerminalConfigure(!cli.headless);

    cel_auto CelEngine engine = {0};
    const CelProfile   prof   = (config.profile != CEL_PROFILE_CUSTOM)
                                    ? config.profile
                                    : CEL_PROFILE_TUI_256K;
    CelResult res = Cel.Engine.create(&engine, .profile = prof, .userData = config.userData);
    if (res != CEL_OK) {
        fprintf(stderr, "CelTuiRun: engine create failed (%s)\n", CelError.message());
        return 1;
    }

    CelSession *const mainSess = Cel.Engine.mainSession(&engine);
    const CelId       rootKey  = (config.rootId != 0u) ? config.rootId : CEL_ID("TuiAppRoot");
    res = Cel.Session.attachRoot(mainSess, rootKey, config.rootFn, config.userData);
    if (res == CEL_OK && config.onSetup != NULL) {
        res = config.onSetup(&engine, mainSess, config.userData);
    }
    if (res != CEL_OK) {
        fprintf(stderr, "CelTuiRun: setup failed (%s)\n", CelError.message());
        return 1;
    }

    if (cli.headless) {
        uint32_t nextKey = 0u;
        for (uint32_t frame = 0u; frame < cli.targetFrames; ++frame) {
            if (cli.targetFrames == 1u) {
                while (nextKey < cli.keyCount) {
                    EmitSyntheticKey(&engine, mainSess, cli.keys[nextKey++]);
                }
            } else if (frame > 0u && nextKey < cli.keyCount) {
                EmitSyntheticKey(&engine, mainSess, cli.keys[nextKey++]);
                while (frame + 1u == cli.targetFrames && nextKey < cli.keyCount) {
                    EmitSyntheticKey(&engine, mainSess, cli.keys[nextKey++]);
                }
            }
            if (config.onFrame != NULL) {
                config.onFrame(&engine, mainSess, frame, config.userData);
            }
            if (Cel.Engine.step(&engine, CEL_TUI_FIXED_DT_MS) != CEL_OK) {
                fprintf(stderr, "CelTuiRun: step %u failed (%s)\n", frame, CelError.message());
                return 1;
            }
            Cel.Session.swapTransactionBatches(mainSess);
            if (Cel.Engine.shouldQuit(&engine)) {
                break;
            }
        }
        return 0;
    }

    /* Interactive 60 FPS TUI session loop */
    if (Cel.Engine.step(&engine, CEL_TUI_FIXED_DT_MS) != CEL_OK) {
        CelTerminalShutdown();
        return 1;
    }
    Cel.Session.swapTransactionBatches(mainSess);

    double   prevMs   = Cel.Thread.monotonicMs();
    uint32_t frameIdx = 1u;
    while (!Cel.Engine.shouldQuit(&engine)) {
        const int32_t key = CelTerminalPollKey();
        if (key == 'q' || key == 'Q') {
            Cel.Engine.requestQuit(&engine);
            break;
        }
        if (key != 0) {
            EmitSyntheticKey(&engine, mainSess, key);
        }

        const double nowMs = Cel.Thread.monotonicMs();
        float        dtMs  = CEL_TUI_FIXED_DT_MS;
        if (prevMs > 0.0 && nowMs > prevMs) {
            dtMs = (float)(nowMs - prevMs);
            dtMs = (dtMs < 1.0f) ? 1.0f : ((dtMs > 100.0f) ? 100.0f : dtMs);
        }
        prevMs = nowMs;

        if (config.onFrame != NULL) {
            config.onFrame(&engine, mainSess, frameIdx, config.userData);
        }
        if (Cel.Engine.step(&engine, dtMs) != CEL_OK) {
            CelTerminalShutdown();
            return 1;
        }
        Cel.Session.swapTransactionBatches(mainSess);
        ++frameIdx;
        if (!Cel.Engine.shouldQuit(&engine)) {
            CelTerminalSleepMs(16u);
        }
    }

    CelTerminalShutdown();
    return 0;
}
