/**
 * @file test_cels_cpp20.cpp
 * @brief Verifies <cels/cels.h> and <cels/cels.hpp> inside a strict C++20
 *        -fno-exceptions -fno-rtti translation unit with zero C++ STL headers.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <cels/cels.hpp>

/* 1. CelData (0-field trigger + multi-field struct) & typed handle in C++20 */
CelData(BridgeFlushTrigger);

CelData(BridgeShaderParams,
    (CelStr,   entryPoint, { "vsMain", 6u }),
    (float,    roughness,  0.5f),
    (uint32_t, binding,    2u),
    (bool,     wireframe,  true)
);

CelData(BridgeReloadSignal,
    (uint32_t, nextBinding, 0u)
);

CelData(BridgeFrameBroadcast,
    (uint32_t, frameIndex, 0u),
    (float,    scale,      1.0f)
);

CEL_DEFINE_HANDLE(BridgeResourceHandle)

static BridgeShaderParams *s_liveParams       = nullptr;
static int                 s_flushTriggers    = 0;
static uint32_t            s_watchedBinding   = 0u;
static int                 s_leafEvalCount    = 0;
static uint32_t            s_bcastLastFrame   = 0u;
static float               s_bcastLastScale   = 0.0f;
static int                 s_secondaryBcasts  = 0;
static bool                s_emitSignalOnInit = false;

CelComposable(BridgeWatcherLeaf, const BridgeShaderParams *, params) {
    const BridgeShaderParams *watched = cels::watch(params);
    assert(watched == params);
    s_watchedBinding = watched->binding;
    s_leafEvalCount += 1;
}

CelComposable(BridgeEmitterChild) {
    if (s_emitSignalOnInit) {
        s_emitSignalOnInit = false;
        cel_signal(BridgeFlushTrigger);
        cel_signal(BridgeReloadSignal, .nextBinding = 17u);
    }
}

CelComposition(BridgeMainComposition) {
    s_liveParams = cel_state(BridgeShaderParams);
    assert(s_liveParams != nullptr);

    cel_connect(BridgeFlushTrigger) {
        s_flushTriggers += 1;
    }

    cel_connect(BridgeReloadSignal, sig) {
        const uint32_t nextB = sig->nextBinding;
        const bool ok = cels::mutate(s_liveParams, [nextB](BridgeShaderParams &p) {
            p.binding = nextB;
        });
        assert(ok);
    }

    cel_subscribe(BridgeFrameBroadcast, msg) {
        s_bcastLastFrame = msg->frameIndex;
        s_bcastLastScale = msg->scale;
    }

    BridgeWatcherLeaf(s_liveParams);
    BridgeEmitterChild();
}

CelComposition(BridgeSecondaryComposition) {
    cel_subscribe(BridgeFrameBroadcast) {
        s_secondaryBcasts += 1;
    }
}

static CelRuntimeConfig MakeProfileConfig(CelProfile profile) noexcept {
    CelRuntimeConfig cfg{};
    cfg.profile = profile;
    return cfg;
}

static void TestCpp20DataInitAndSchema(void) {
    const BridgeShaderParams defaults = cels::init(_CelDefaults_BridgeShaderParams);
    assert(CelString.equals(defaults.entryPoint, CelStr("vsMain")));
    assert(defaults.roughness == 0.5f);
    assert(defaults.binding == 2u);
    assert(defaults.wireframe == true);

    const BridgeFrameBroadcast kwBcast =
        CEL_KWARGS(BridgeFrameBroadcast, .frameIndex = 7u, .scale = 1.5f);
    assert(kwBcast.frameIndex == 7u && kwBcast.scale == 1.5f);

    /* Explicit 0.0f, 0u, and false overrides MUST NOT fall back to CelData defaults */
    const BridgeShaderParams zeroed = CelCppInit(BridgeShaderParams, [](BridgeShaderParams &p) {
        p.roughness = 0.0f;
        p.binding   = 0u;
        p.wireframe = false;
    });
    assert(zeroed.roughness == 0.0f);
    assert(zeroed.binding == 0u);
    assert(zeroed.wireframe == false);
    assert(CelString.equals(zeroed.entryPoint, CelStr("vsMain")));

    /* Direct C++20 CelInit(Type, .field = ...) macro also preserves zero overrides */
    const BridgeShaderParams macroInit =
        CelInit(BridgeShaderParams, .roughness = 0.0f, .binding = 0u, .wireframe = false);
    assert(macroInit.roughness == 0.0f && macroInit.binding == 0u && !macroInit.wireframe);

    const CelStructSchema *schema = cel_schema(BridgeShaderParams);
    assert(schema != nullptr);
    assert(schema->size == sizeof(BridgeShaderParams));
    assert(schema->fieldCount == 4u);
    assert(CelSchema.hasPointerFields(schema) == true);
}

static void TestCpp20ArenasSlabAutoMemStringsAndPool(void) {
    CelError.clear();
    const CelResult err = CelError.report(
        CEL_ERR_INVALID_ARG, "cpp20.bridge", cel_source_here(), "simulated bridge diagnostic");
    assert(err == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);
    CelError.clear();

    CelStr promoted = CelStr("");
    {
        cels::Arena outer;
        {
            cels::Arena innerScratch;
            uint32_t *scratch = static_cast<uint32_t *>(
                CelMemory.allocArrayZeroed(nullptr, sizeof(uint32_t), 64u));
            assert(scratch != nullptr);
            scratch[0] = 42u;

            cels::Retain retainToOuter;
            const CelStr formatted = CelString.format("binding=%u", scratch[0]);
            promoted = CelString.retain(formatted);
        }
        assert(CelString.equals(promoted, CelStr("binding=42")));

        CelSlotPool pool{};
        assert(CelPoolInit(&pool, nullptr, BridgeShaderParams, 16u) == CEL_OK);
        const BridgeShaderParams item = CelCppInit(BridgeShaderParams);
        const BridgeResourceHandle h =
            CelPoolAdd(&pool, BridgeResourceHandle, BridgeShaderParams, &item);
        assert(!BridgeResourceHandle_isNull(h));

        BridgeShaderParams *mutPtr =
            CelPoolGetMut(&pool, BridgeResourceHandle, BridgeShaderParams, h);
        assert(mutPtr != nullptr && mutPtr->binding == 2u);
        mutPtr->binding = 88u;

        const BridgeShaderParams *constPtr =
            CelPoolGet(&pool, BridgeResourceHandle, BridgeShaderParams, h);
        assert(constPtr != nullptr && constPtr->binding == 88u);
        assert(CelPoolFree(&pool, BridgeResourceHandle, h) == CEL_OK);
        assert(CelPoolGet(&pool, BridgeResourceHandle, BridgeShaderParams, h) == nullptr);
    }

    /* Zero-syscall 8 KiB stack cels::SlabArena<8192> */
    {
        cels::SlabArena<8192u> slabArena;
        uint8_t *buf = static_cast<uint8_t *>(CelMemory.allocZeroed(nullptr, 1024u));
        assert(buf != nullptr);
        assert((reinterpret_cast<uintptr_t>(buf) % 16u) == 0u);
    }

    /* Move-only cels::AutoMem ownership transfer & clear */
    {
        cels::AutoMem firstMem;
        const CelStr s1 = CelString.retainTo(firstMem.get(), CelStr("slang_kernel"));
        assert(CelString.equals(s1, CelStr("slang_kernel")));

        cels::AutoMem movedMem(static_cast<cels::AutoMem &&>(firstMem));
        assert(firstMem.get()->magic == 0u);
        assert(movedMem.get()->magic == CEL_MEM_MAGIC);
        assert(CelString.equals(s1, CelStr("slang_kernel")));
        movedMem.clear();
        assert(movedMem.get()->offset == 0u);
    }
}

static void TestCpp20AutoSessionAutoEngineSignalsAndBroadcasts(void) {
    /* 1. Standalone cels::AutoSession + 0-frame cel_signal/cel_connect + cels::watch/mutate */
    {
        s_liveParams       = nullptr;
        s_flushTriggers    = 0;
        s_watchedBinding   = 0u;
        s_leafEvalCount    = 0;
        s_emitSignalOnInit = true;

        cels::AutoSession session;
        assert(Cel.Session.create(
                   session.get(),
                   MakeProfileConfig(CEL_PROFILE_MICRO_16K)) == CEL_OK);
        assert(Cel.Session.attachRoot(
                   session.get(), CEL_ID("CppSessionRoot"), BridgeMainComposition, nullptr) == CEL_OK);

        /* Single step mounts, emits signals, mutates binding 2 -> 17, and converges */
        assert(Cel.Session.step(session.get(), 16.0f) == CEL_OK);
        assert(s_flushTriggers == 1);
        assert(s_liveParams != nullptr && s_liveParams->binding == 17u);
        assert(s_watchedBinding == 17u);

        const int prevLeafRuns = s_leafEvalCount;
        const bool mutated = cels::mutate(s_liveParams, [](BridgeShaderParams &next) {
            next.binding   = 33u;
            next.roughness = 0.125f;
        });
        assert(mutated);
        assert(Cel.Session.step(session.get(), 16.0f) == CEL_OK);
        assert(s_leafEvalCount == prevLeafRuns + 1);
        assert(s_liveParams->binding == 33u && s_liveParams->roughness == 0.125f);
        assert(s_watchedBinding == 33u);
    }

    /* 2. Multi-session cels::AutoEngine + cel_broadcast / cel_subscribe */
    {
        s_liveParams       = nullptr;
        s_bcastLastFrame   = 0u;
        s_bcastLastScale   = 0.0f;
        s_secondaryBcasts  = 0;
        s_emitSignalOnInit = false;

        cels::AutoEngine engine;
        assert(Cel.Engine.create(
                   engine.get(),
                   MakeProfileConfig(CEL_PROFILE_TUI_256K)) == CEL_OK);

        CelSession *mainSess = Cel.Engine.mainSession(engine.get());
        CelSession *secSess  = nullptr;
        assert(Cel.Engine.createSession(
                   engine.get(), CelStr("inspector"), CEL_PROFILE_MICRO_16K, &secSess) == CEL_OK);
        assert(mainSess != nullptr && secSess != nullptr);

        assert(Cel.Session.attachRoot(
                   mainSess, CEL_ID("EngineMain"), BridgeMainComposition, nullptr) == CEL_OK);
        assert(Cel.Session.attachRoot(
                   secSess, CEL_ID("EngineSec"), BridgeSecondaryComposition, nullptr) == CEL_OK);
        assert(Cel.Engine.step(engine.get(), 16.0f) == CEL_OK);

        /* Ambient broadcast + explicit (&engine) broadcast */
        cel_broadcast(BridgeFrameBroadcast, .frameIndex = 10u, .scale = 2.0f);
        assert(Cel.Engine.step(engine.get(), 16.0f) == CEL_OK);
        assert(s_bcastLastFrame == 10u && s_bcastLastScale == 2.0f);
        assert(s_secondaryBcasts == 1);

        CelEngine *rawEngine = engine.get();
        cel_broadcast((rawEngine), BridgeFrameBroadcast, .frameIndex = 24u, .scale = 4.5f);
        assert(Cel.Engine.step(engine.get(), 16.0f) == CEL_OK);
        assert(s_bcastLastFrame == 24u && s_bcastLastScale == 4.5f);
        assert(s_secondaryBcasts == 2);
        s_liveParams = nullptr;
    }
}

int main(void) {
    assert(strcmp(CelsGetVersionString(), "1.0.0") == 0);
    assert(CelsGetVersionCode() == 0x01000000u);

    TestCpp20DataInitAndSchema();
    TestCpp20ArenasSlabAutoMemStringsAndPool();
    TestCpp20AutoSessionAutoEngineSignalsAndBroadcasts();

    puts("C++20 (-fno-exceptions -fno-rtti) <cels/cels.hpp> interop suite passed.");
    return 0;
}
