/** @file app.c
 * @brief Standalone entry point for `cel_example_window`.
 */
#include "composition/window.h"
#include "tui_runner.h"

int main(int argc, char **argv) {
    return CelTuiRun(argc, argv, (CelTuiAppConfig){
        .title   = CelStr("CELS Declarative Window"),
        .profile = CEL_PROFILE_TUI_256K,
        .rootId  = CEL_ID("WindowAppRoot"),
        .rootFn  = WindowAppRoot
    });
}
