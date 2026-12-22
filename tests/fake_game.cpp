// A stand-in for Minecraft, for tools/smoke.ps1: a window of LWJGL's class that draws frames with OpenGL and
// nothing else. Built as javaw.exe, since that's what the launcher looks for. It has no Java inside.
#include <windows.h>

#include <GL/gl.h>

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, PWSTR, int) {
    WNDCLASSW c{};
    c.style = CS_OWNDC;
    c.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT {
        if (m == WM_DESTROY) PostQuitMessage(0);
        return DefWindowProcW(w, m, a, b);
    };
    c.hInstance = self;
    c.lpszClassName = L"LWJGL";
    RegisterClassW(&c);
    HWND w = CreateWindowExW(0, L"LWJGL", L"Minecraft 1.8.9", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 854, 480, nullptr, nullptr, self, nullptr);
    HDC dc = GetDC(w);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.cColorBits = 32;
    if (!SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd) || !wglMakeCurrent(dc, wglCreateContext(dc))) return 2;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        glClearColor(0.45f, 0.65f, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        SwapBuffers(dc);
        Sleep(16);
    }
}
