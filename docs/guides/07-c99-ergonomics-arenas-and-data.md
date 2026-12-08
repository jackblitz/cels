# 07. C99 Ergonomics, Scoped Arenas & Data Reflection

Even before mounting a reactive UI or composition tree, `#include <cels/cels.h>` provides five zero-dependency **ISO C99 language-ergonomics pillars** that eliminate manual `malloc`/`free` churn, `snprintf` buffer juggling, zero-override traps, dangling pointers, and `stderr` error noise—plus pure in-memory state migration hooks and an optional `<cels/cels.hpp>` C++20 RAII overlay.

---

## 1. `CelData`, `CelInit` & `cel_schema` Reflection

In raw C99, adding a config or state struct usually requires writing the `typedef struct`, a separate `_InitDefaults()` helper, and hand-rolled serialization/inspector tables—while naive `val != 0 ? val : defaultVal` fallbacks clobber valid `0` or `false` overrides.

`CelData` declares all three in one place (supporting `0` to `64` fields):

```c
#include <cels/cels.h>

/* 0-field trigger struct */
CelData(FlushCacheSignal);

/* Struct with defaults + compile-time & runtime reflection */
CelData(TlsEndpointConfig,
    (CelStr,   host,       { "127.0.0.1", 9u }),
    (uint32_t, port,       8443u),
    (uint32_t, maxRetries, 3u),
    (float,    timeoutSec, 2.5f),
    (bool,     verifyPeer, true)
);

void ConfigureEndpoints(void) {
    /* 1. All declared defaults */
    const TlsEndpointConfig prod = CelInit(TlsEndpointConfig);

    /* 2. Named overrides: explicit 0u, 0.0f, and false are preserved verbatim! */
    const TlsEndpointConfig local = CelInit(TlsEndpointConfig,
        .port       = 8080u,
        .maxRetries = 0u,
        .verifyPeer = false
    );

    /* 3. Runtime field reflection (offsets, types, sizes, default pointers) */
    const CelStructSchema *schema = cel_schema(TlsEndpointConfig);
    const CelFieldDesc    *portField = CelSchema.findField(schema, CelStr("port"));
    (void)prod; (void)local; (void)portField;
}
```

For pre-existing third-party or ABI-locked C structs and enums, attach reflection manually via `CEL_STRUCT_SCHEMA(Type, CEL_FIELD_DESC(...))` and `CEL_ENUM_SCHEMA(EnumType, ...)`.

---

## 2. Scoped C99 Bump Arenas (`CelArena`, `CelRetain`, `CelSlabArena`, `CelMemory`)

CELS organizes memory lifetimes into clean lexical tiers so application code never threads `Arena *` parameters through every function or leaks buffers on early `return`:

| Tier | Construct | Backing & Rewind Semantics |
| :--- | :--- | :--- |
| **Transient Text** | `CelString.format(...)` | 256 KiB thread-local virtual scratch ring (zero arena block needed). |
| **Temporary Work** | `CelArena { ... }` | Alternating 64 MiB TLS virtual bump arena; rewinds in $O(1)$ on `}` **or early `return`** (`0xDD` poisoned in `Debug`). |
| **Promoted Return Output** | `CelRetain { ... }` | Routes allocations inside `CelArena` directly into the caller's enclosing arena with zero copying. |
| **Zero-Syscall Fixed Budget** | `CelSlabArena(CEL_KB(16)) { ... }` | 64-byte-aligned fixed C99 stack buffer carved with zero OS syscalls and zero VLAs. |
| **Long-Lived Engine Cache** | `CelMem` / `CelMemory` | Explicit subsystem arena (`CelMemory.create()`, `CelMemory.clear(&mem)`, `CelMemory.drop(&mem)`, or `cel_auto CelMem`). |

```c
CelResult FormatEndpointSummary(TlsEndpointConfig cfg, CelStr *outSummary) {
    CelArena {
        /* Allocated in inner scratch CelArena; automatically freed on ANY return path */
        uint32_t *attemptHistogram = CelAllocArray(uint32_t, 128u);
        if (attemptHistogram == NULL) {
            return CEL_ERR_OUT_OF_MEMORY;
        }
        attemptHistogram[0] = cfg.maxRetries;

        /* Retain ONLY the surviving output string into the caller's outer arena */
        CelRetain {
            *outSummary = CelString.retain(CelString.format(
                "%.*s:%u (retries=%u, tls=%s)",
                CEL_STR_FMT(cfg.host),
                cfg.port,
                attemptHistogram[0],
                cfg.verifyPeer ? "strict" : "off"
            ));
            return CEL_OK;
        }
    }
    return CEL_OK;
}
```

---

## 3. Value Slices & Zero-Arena `CelString` (`CelStr`, `CelBytes`)

Pass 16-byte `(data, len)` slices (`CelStr` and `CelBytes`) instead of loose `(const char *, size_t)` pairs:

- **Compile-time string literal ($O(1)$, zero `strlen`)**: `CelStr("manifest.json")`
- **Pointer + byte length**: `CelStr(ptr, len)` and `CelBytes(bytesPtr, byteLen)`
- **`printf` formatting helper**: `printf("%.*s\n", CEL_STR_FMT(str));`
- **Zero-arena formatting**: `CelString.format("frame=%u dt=%.2f", frame, dtMs)`
- **Persistence**: `CelString.retain(str)` (into active `CelArena` / `CelRetain`) or `CelString.retainTo(&cacheMem, str)` (into explicit `CelMem`)
- **C-string boundary conversion**: `CelString.toCstr(str)` when calling libc `fopen`
- **Inline hot queries**: `CelString.equals`, `CelString.startsWith`, `CelString.endsWith`, `CelString.subslice`, and 64-bit FNV-1a `CelString.hash64`

---

## 4. Quiet Thread-Local Diagnostics (`CelResult` & `CelError`)

Every fallible API returns `CelResult` (`CEL_OK == 0`) and records structured `{ code, severity, domain, origin, message }` diagnostics in thread-local `CelError` storage without spamming `stderr`:

```c
CelResult ValidatePort(uint32_t port) {
    if (port == 0u || port > 65535u) {
        return CelError.report(
            CEL_ERR_INVALID_ARG,
            "net.config",
            cel_source_here(),
            CelString.toCstr(CelString.format("Port %u is outside 1..65535", port))
        );
    }
    return CEL_OK;
}

/* At top-level CLI or test boundaries: */
if (ValidatePort(0u) != CEL_OK) {
    /* Inspect CelError.code(), CelError.message(), CelError.last(), or print: */
    CelError.print();
    CelError.clear();
}
```

---

## 5. Generational Handles & `CelSlotPool`

Replace raw heap pointers across subsystems with 64-bit generation-checked handles (`{ uint32_t id; uint32_t generation; }`):

```c
CEL_DEFINE_HANDLE(ConnectionHandle)

void RunPoolDemo(TlsEndpointConfig cfg) {
    CelArena {
        CelSlotPool pool = {0};
        if (CelPoolInit(&pool, NULL, TlsEndpointConfig, 32u) != CEL_OK) { return; }

        const ConnectionHandle h = CelPoolAdd(&pool, ConnectionHandle, TlsEndpointConfig, &cfg);
        TlsEndpointConfig *live  = CelPoolGet(&pool, ConnectionHandle, TlsEndpointConfig, h);
        (void)live;

        (void)CelPoolFree(&pool, ConnectionHandle, h);
        /* Slot generation bumped: CelPoolGet(..., h) now safely returns NULL! */
    }
}
```

---

## 6. In-Memory State Snapshots, Hydration & Schema Migration

External hot-reload engines and state inspectors interact with live `CelSession` state through four pure in-memory `Cel.Session` hooks (zero `.dll`/`.so` loader code inside `cels`):

```c
static bool InspectStateCell(const CelStateView *view, void *userData) {
    uint32_t *count = (uint32_t *)userData;
    (*count)++;
    const char *name = (view->schema != NULL) ? view->schema->typeName : "<raw>";
    printf("Cell %s: path=0x%016llx (%zu B)\n",
           name, (unsigned long long)view->pathKey, view->size);
    return true;
}

void ReloadRootInPlace(CelSession *session, CelRootFn reloadedRootFn) {
    uint32_t cellCount = 0u;
    Cel.Session.visitStates(session, InspectStateCell, &cellCount);

    /* Rebind root & re-evaluate all groups non-destructively.
     * Resized CelData cel_state structs automatically migrate matching fields! */
    Cel.Session.attachRoot(session, CEL_ID("MainRoot"), reloadedRootFn, NULL);
    Cel.Session.invalidateAll(session);
    (void)Cel.Session.step(session, 0.0f);
}
```

Use `Cel.Session.hydrateState(session, pathKey, typeId, CelBytes(buf, len))` to restore validated snapshots into `backBuffer`, and `Cel.Session.setMigrateHook(session, hookFn, userData)` when custom semantic field conversions are needed after automatic `CelSchema` migration.

---

## 7. Optional C++20 Bridge Overlay (`<cels/cels.hpp>`)

All `<cels/*.h>` headers compile cleanly in both strict ISO C99 and C++20 (`-std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic -Werror`). For private `src/*_bridge.cpp` SDK adapters, `<cels/cels.hpp>` provides zero-ABI-change RAII helpers (`cels::Arena`, `cels::Retain`, `cels::SlabArena<Bytes>`, `cels::AutoMem`, `cels::AutoSession`, `cels::AutoEngine`, `CelCppInit`, `cels::watch`, `cels::mutate`).

---

## Next Steps

- Proceed to [08. Events, Signals & Broadcasts](08-events-signals-broadcasts.md) to connect components and worker threads with CELS's 2-tier messaging system.
