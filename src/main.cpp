// onethou entry point.
#include "app/App.h"
#include "platform/FileDialog.h"

#include <windows.h>
#include <objbase.h>
#include <ole2.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    const bool ownsCom = SUCCEEDED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    const bool ownsOle = SUCCEEDED(::OleInitialize(nullptr));
    int exitCode = 0;
    {
        onethou::app::App app;
        if (!app.initialise()) {
            acm::platform::messageDialog(nullptr, "onethou could not start", app.errorText(), true);
            exitCode = 1;
        } else {
            exitCode = app.run();
        }
    }
    if (ownsOle) ::OleUninitialize();
    if (ownsCom) ::CoUninitialize();
    return exitCode;
}
