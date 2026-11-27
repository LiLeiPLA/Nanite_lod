#include "viewer_app.h"
#include <cstdio>

int main() {
    // Preserve console and validation-layer output after the window exits.
    FILE* log_file = nullptr;
    freopen_s(&log_file, "unified_viewer_console.log", "a", stdout);
    freopen_s(&log_file, "unified_viewer_console.log", "a", stderr);
    UnifiedViewerApp app;
    app.run();
    return 0;
}
