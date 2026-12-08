#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* 1. Tier-1 Intra-Session Signals (cel_signal <-> cel_connect, 0-Frame)     */
/* ========================================================================= */

CelData(ResetTriggerSignal);

CelData(ClickSignal,
    (int32_t, button, 0),
    (int32_t, mouseX, 0),
    (int32_t, mouseY, 0)
);

CelData(ModalViewState,
    (int32_t, clickCount, 0),
    (int32_t, lastX,      0),
    (int32_t, resets,     0)
);

static ModalViewState *s_modalState          = NULL;
static bool            s_emitButtonsOnce     = false;
static int             s_triggerConnectCount = 0;
static int             s_breakConnectCount   = 0;
static int32_t         s_badgeObservedClicks = 0;
static int32_t         s_badgeObservedResets = 0;

CelComposable(ButtonEmitterChild) {
    if (!s_emitButtonsOnce) {
        s_emitButtonsOnce = true;
        cel_signal(ResetTriggerSignal);
        cel_signal(ClickSignal, .button = 1, .mouseX = 120, .mouseY = 240);
        cel_signal(ClickSignal, .button = 2, .mouseX = 300, .mouseY = 400);
    }
}

CelComposable(BreakSafeSignalObserver) {
    /* Early break out of 2-loop cel_connect MUST still invoke CelEventPollEnd */
    cel_connect(ClickSignal, ev) {
        assert(ev != NULL);
        s_breakConnectCount += 1;
        break;
    }
}

CelComposable(TriggerOnlySignalObserver) {
    cel_connect(ResetTriggerSignal) {
        s_triggerConnectCount += 1;
    }
}

CelComposable(ModalStatusBadge, const ModalViewState *, st) {
    const ModalViewState *w = (const ModalViewState *)Cel.State.watch(st);
    assert(w == st);
    s_badgeObservedClicks = w->clickCount;
    s_badgeObservedResets = w->resets;
}

CelComposable(ModalParent) {
    cel_connect(ResetTriggerSignal) {
        cel_mutate(s_modalState) {
            this->resets += 1;
        }
    }
    cel_connect(ClickSignal, ev) {
        const int32_t mx = ev->mouseX;
        cel_mutate(s_modalState) {
            this->clickCount += 1;
            this->lastX       = mx;
        }
    }

    TriggerOnlySignalObserver();
    BreakSafeSignalObserver();
    ModalStatusBadge(s_modalState);
    ButtonEmitterChild();
}

CelComposition(IntraSessionSignalRoot) {
    s_modalState = cel_state(ModalViewState);
    ModalParent();
}

static void TestIntraSessionSignalSameStepConvergence(void) {
    s_modalState          = NULL;
    s_emitButtonsOnce     = false;
    s_triggerConnectCount = 0;
    s_breakConnectCount   = 0;
    s_badgeObservedClicks = 0;
    s_badgeObservedResets = 0;

    cel_auto CelSession session = {0};
    assert(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&session, CEL_ID("SignalRoot"), IntraSessionSignalRoot, NULL) == CEL_OK);

    /* Single step mounts tree, emits signals, runs cel_connect, mutates state, and converges! */
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(session.eventHandlerDepth == 0u);
    assert(s_triggerConnectCount == 1);
    assert(s_breakConnectCount == 1);
    assert(s_modalState != NULL);
    assert(s_modalState->clickCount == 2);
    assert(s_modalState->lastX == 300);
    assert(s_modalState->resets == 1);
    assert(s_badgeObservedClicks == 2);
    assert(s_badgeObservedResets == 1);

    /* Subsequent quiet step consumes zero duplicate events */
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(s_triggerConnectCount == 1);
    assert(s_modalState->clickCount == 2);
}

/* ========================================================================= */
/* 2. Tier-2 Cross-Session Broadcasts (cel_broadcast <-> cel_subscribe)      */
/* ========================================================================= */

CelData(SyncPingBroadcast);

CelData(DamageBroadcast,
    (int32_t, targetId, 0),
    (float,   amount,   0.0f)
);

CelData(AudioBroadcast,
    (CelStr, clip,   { "sfx.wav", 7u }),
    (float,  volume, 1.0f)
);

static int   s_mainDamageHits = 0;
static int   s_hudDamageHits  = 0;
static float s_hudLastDamage  = 0.0f;
static int   s_hudAudioHits   = 0;
static float s_hudLastVolume  = 0.0f;
static int   s_hudPingHits    = 0;

CelComposition(MainBroadcastListenerRoot) {
    cel_subscribe(DamageBroadcast, msg) {
        assert(msg->targetId == 99);
        s_mainDamageHits += 1;
        break;
    }
}

CelComposition(HudBroadcastListenerRoot) {
    cel_subscribe(DamageBroadcast, msg) {
        s_hudDamageHits += 1;
        s_hudLastDamage  = msg->amount;
    }
    cel_subscribe(AudioBroadcast, audio) {
        s_hudAudioHits += 1;
        s_hudLastVolume = audio->volume;
    }
    cel_subscribe(SyncPingBroadcast) {
        s_hudPingHits += 1;
    }
}

static void TestCrossSessionEngineBroadcastAndSubscribe(void) {
    s_mainDamageHits = 0;
    s_hudDamageHits  = 0;
    s_hudLastDamage  = 0.0f;
    s_hudAudioHits   = 0;
    s_hudLastVolume  = 0.0f;
    s_hudPingHits    = 0;

    cel_auto CelEngine engine = {0};
    assert(Cel.Engine.createDefault(&engine) == CEL_OK);

    CelSession *mainSession = Cel.Engine.mainSession(&engine);
    assert(mainSession != NULL);
    assert(Cel.Engine.getSession(&engine, CelStr("main")) == mainSession);
    assert(Cel.Engine.findSession(&engine, CelStr("root")) == mainSession);

    CelSession *hudSession = NULL;
    assert(Cel.Engine.createSession(&engine, CelStr("hud"), CEL_PROFILE_TUI_256K, &hudSession) == CEL_OK);
    assert(hudSession != NULL && hudSession != mainSession);
    assert(Cel.Engine.getSession(&engine, CelStr("hud")) == hudSession);
    assert(Cel.Engine.findSession(&engine, CelStr("hud")) == hudSession);

    /* Idempotent lookup via createSession with existing name returns same pointer */
    CelSession *sameHud = NULL;
    assert(Cel.Engine.createSession(&engine, CelStr("hud"), CEL_PROFILE_TUI_256K, &sameHud) == CEL_OK);
    assert(sameHud == hudSession);

    assert(Cel.Session.attachRoot(mainSession, CEL_ID("MainSub"), MainBroadcastListenerRoot, NULL) == CEL_OK);
    assert(Cel.Session.attachRoot(hudSession, CEL_ID("HudSub"), HudBroadcastListenerRoot, NULL) == CEL_OK);

    /* Mount both sessions so broadcast subscriptions register */
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_mainDamageHits == 0 && s_hudDamageHits == 0 && s_hudAudioHits == 0);

    /* Emit ambient kwargs, ambient 0-arg trigger, and explicit (&engine) broadcasts */
    cel_broadcast(AudioBroadcast, .clip = CelStr("boom.wav"), .volume = 0.85f);
    cel_broadcast(SyncPingBroadcast);
    cel_broadcast((&engine), DamageBroadcast, .targetId = 99, .amount = 88.5f);

    assert(Cel.Engine.needsStep(&engine) == true);
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);

    assert(s_mainDamageHits == 1);
    assert(s_hudDamageHits == 1 && s_hudLastDamage == 88.5f);
    assert(s_hudAudioHits == 1 && s_hudLastVolume == 0.85f);
    assert(s_hudPingHits == 1);

    /* Subsequent quiet step consumes zero duplicates */
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_mainDamageHits == 1 && s_hudDamageHits == 1 && s_hudPingHits == 1);
}

/* ========================================================================= */
/* 3. Multi-Threaded Worker Session + Engine Thread + Foreign Thread Bus     */
/* ========================================================================= */

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS

CelData(WorkerMetricBroadcast,
    (int32_t, sourceId, 0),
    (int32_t, value,    0)
);

static uint32_t s_workerEmittedCount = 0u;
static uint32_t s_workerSeenFromMain = 0u;
static int32_t  s_mainSumSource1     = 0;
static int32_t  s_mainSumSource2     = 0;
static int32_t  s_mainSumSource3     = 0;
static uint32_t s_mainCountSource1   = 0u;
static uint32_t s_mainCountSource2   = 0u;
static uint32_t s_mainCountSource3   = 0u;

CelComposition(ThreadedWorkerActorRoot) {
    /* Worker session runs on its own OS thread: ambient cel_broadcast & cel_subscribe! */
    cel_subscribe(WorkerMetricBroadcast, msg) {
        if (msg->sourceId == 99) {
            __atomic_add_fetch(&s_workerSeenFromMain, 1u, __ATOMIC_RELAXED);
        }
    }
    const uint32_t n = __atomic_load_n(&s_workerEmittedCount, __ATOMIC_RELAXED);
    if (n < 8u) {
        __atomic_store_n(&s_workerEmittedCount, n + 1u, __ATOMIC_RELAXED);
        cel_broadcast(WorkerMetricBroadcast, .sourceId = 1, .value = 10);
        Cel.Session.invalidateAll(Cel.Session.current());
    }
}

CelComposition(MainConcurrentCollectorRoot) {
    cel_subscribe(WorkerMetricBroadcast, msg) {
        if (msg->sourceId == 1) {
            s_mainSumSource1   += msg->value;
            s_mainCountSource1 += 1u;
        } else if (msg->sourceId == 2) {
            s_mainSumSource2   += msg->value;
            s_mainCountSource2 += 1u;
        } else if (msg->sourceId == 3) {
            s_mainSumSource3   += msg->value;
            s_mainCountSource3 += 1u;
        }
    }
}

static void EngineBoundPublisherThread(void *userData) {
    (void)userData;
    /* Engine-spawned thread has s_tlsCurrentEngine auto-bound -> ambient cel_broadcast works! */
    for (int32_t i = 1; i <= 16; ++i) {
        cel_broadcast(WorkerMetricBroadcast, .sourceId = 2, .value = i);
    }
}

static void ForeignOsPublisherThread(void *userData) {
    CelEngine *eng = (CelEngine *)userData;
    /* Raw Cel.Thread.spawn foreign thread has no ambient TLS engine -> explicit (&engine)! */
    for (int32_t i = 1; i <= 16; ++i) {
        cel_broadcast((eng), WorkerMetricBroadcast, .sourceId = 3, .value = i * 2);
    }
}

static void TestMultiThreadedEngineWorkerAndForeignBroadcasts(void) {
    __atomic_store_n(&s_workerEmittedCount, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&s_workerSeenFromMain, 0u, __ATOMIC_RELAXED);
    s_mainSumSource1   = 0;
    s_mainSumSource2   = 0;
    s_mainSumSource3   = 0;
    s_mainCountSource1 = 0u;
    s_mainCountSource2 = 0u;
    s_mainCountSource3 = 0u;

    cel_auto CelEngine engine = {0};
    assert(Cel.Engine.create(
               &engine,
               .profile           = CEL_PROFILE_TUI_256K,
               .broadcastCapacity = 256u,
               .maxEvents         = 128u) == CEL_OK);

    CelSession *mainSession = Cel.Engine.mainSession(&engine);
    assert(Cel.Session.attachRoot(
               mainSession, CEL_ID("MainCollector"), MainConcurrentCollectorRoot, NULL) == CEL_OK);
    assert(Cel.Engine.step(&engine, 4.0f) == CEL_OK);

    /* 1. Spawn actor worker session on background OS thread (APP_1M holds 64 events/frame) */
    assert(Cel.Engine.spawnWorkerSession(
               &engine, CelStr("worker"), CEL_PROFILE_APP_1M,
               ThreadedWorkerActorRoot, NULL, 2u) == CEL_OK);

    /* 2. Spawn engine-bound helper thread + raw foreign OS thread concurrently */
    CelThread engThread     = { {0} };
    CelThread foreignThread = { {0} };
    assert(Cel.Engine.spawnThread(&engine, &engThread, EngineBoundPublisherThread, NULL) == CEL_OK);
    assert(Cel.Thread.spawn(&foreignThread, ForeignOsPublisherThread, &engine) == CEL_OK);

    /* Also broadcast a message from main thread to verify worker session receives it */
    cel_broadcast((&engine), WorkerMetricBroadcast, .sourceId = 99, .value = 777);

    Cel.Engine.joinThread(&engThread);
    Cel.Thread.join(&foreignThread);

    /* Step mainSession until all 8 worker + 16 engine-thread + 16 foreign-thread messages arrive */
    for (uint32_t attempt = 0u; attempt < 250u; ++attempt) {
        assert(Cel.Engine.step(&engine, 4.0f) == CEL_OK);
        if (s_mainCountSource1 == 8u &&
            s_mainCountSource2 == 16u &&
            s_mainCountSource3 == 16u &&
            __atomic_load_n(&s_workerSeenFromMain, __ATOMIC_RELAXED) >= 1u) {
            break;
        }
        Cel.Thread.sleepMs(2u);
    }

    assert(s_mainCountSource1 == 8u && s_mainSumSource1 == 80);
    assert(s_mainCountSource2 == 16u && s_mainSumSource2 == 136);  /* sum(1..16) = 136 */
    assert(s_mainCountSource3 == 16u && s_mainSumSource3 == 272);  /* 2 * 136 = 272    */
    assert(__atomic_load_n(&s_workerSeenFromMain, __ATOMIC_RELAXED) >= 1u);

    Cel.Engine.requestQuit(&engine);
    Cel.Engine.drop(&engine);
}

#endif /* CELS_ENABLE_THREADS */

static const TestCase s_eventTests[] = {
    { "TestIntraSessionSignalSameStepConvergence",
      "Tier-1 0-arg & kwargs cel_signal <-> 1/2-arg break-safe cel_connect 0-frame convergence",
      TestIntraSessionSignalSameStepConvergence },
    { "TestCrossSessionEngineBroadcastAndSubscribe",
      "Tier-2 ambient & (&engine) cel_broadcast <-> cel_subscribe across multiple sessions",
      TestCrossSessionEngineBroadcastAndSubscribe }
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    ,
    { "TestMultiThreadedEngineWorkerAndForeignBroadcasts",
      "Concurrent broadcasts from worker session, engine thread, and foreign Cel.Thread into mainSession",
      TestMultiThreadedEngineWorkerAndForeignBroadcasts }
#endif
};

static const TestSuite s_eventSuite = {
    .name        = "event",
    .description = "2-tier lock-free intra-session signals and thread-safe cross-session broadcasts",
    .tests       = s_eventTests,
    .testCount   = sizeof(s_eventTests) / sizeof(s_eventTests[0])
};

const TestSuite *GetEventTestSuite(void) {
    return &s_eventSuite;
}
