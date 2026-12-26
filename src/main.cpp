#include "ui/main_window.h"

#include <objbase.h>
#include <windows.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comInit = SUCCEEDED(comHr);

    int exitCode = 0;
    {
        fem::ui::MainWindow window;
        if (window.create(hInstance, nCmdShow)) {
            exitCode = window.runMessageLoop();
        } else {
            exitCode = 1;
        }
    }

    if (comInit) {
        CoUninitialize();
    }
    return exitCode;
}
