// A stand-in for Minecraft, for tools/smoke.ps1: a window of LWJGL's class that draws frames with OpenGL and
// nothing else. Built as javaw.exe, since that's what the launcher looks for. It has no Java inside.
// It ends with code 3 if a frame comes back with its OpenGL settings changed. Given a file name, it opens the menu
// once Gooseify is in, and after it's unloaded writes there what's different from before.
#include <windows.h>
#include <tlhelp32.h>

#include <GL/gl.h>

#include <cstdio>
#include <cstring>
#include <iterator>
#include <set>
#include <string>

namespace {

// Settings Gooseify's drawing changes, at values it doesn't use itself.
void SetUp(GLuint texture) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_ONE, GL_ZERO);
    glShadeModel(GL_FLAT);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glViewport(3, 5, 200, 100);
    glScissor(7, 9, 50, 40);
    glColor4f(0.25f, 0.5f, 0.75f, 1);
    glMatrixMode(GL_TEXTURE);
    glEnableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

std::string Settings() {
    std::string out;
    for (const GLenum what : {GL_TEXTURE_BINDING_2D, GL_DEPTH_TEST, GL_CULL_FACE, GL_BLEND, GL_TEXTURE_2D, GL_SCISSOR_TEST, GL_BLEND_SRC, GL_BLEND_DST,
                              GL_SHADE_MODEL, GL_POLYGON_MODE, GL_VIEWPORT, GL_SCISSOR_BOX, GL_MATRIX_MODE, GL_NORMAL_ARRAY, GL_VERTEX_ARRAY,
                              GL_COLOR_ARRAY, GL_TEXTURE_COORD_ARRAY, GL_ATTRIB_STACK_DEPTH, GL_CLIENT_ATTRIB_STACK_DEPTH, GL_MODELVIEW_STACK_DEPTH,
                              GL_PROJECTION_STACK_DEPTH}) {
        GLint v[4]{};
        glGetIntegerv(what, v);
        for (const GLint i : v) out += std::to_string(i) + " ";
    }
    GLint env = 0;
    glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &env);
    GLfloat color[4]{};
    glGetFloatv(GL_CURRENT_COLOR, color);
    out += std::to_string(env);
    for (const GLfloat c : color) out += " " + std::to_string((int)(c * 100 + 0.5f));
    return out;
}

std::set<std::wstring> Modules() {
    std::set<std::wstring> out;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    MODULEENTRY32W m{};
    m.dwSize = sizeof m;
    for (BOOL more = snap != INVALID_HANDLE_VALUE && Module32FirstW(snap, &m); more; more = Module32NextW(snap, &m)) out.insert(m.szModule);
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    return out;
}

int Threads() {
    int n = 0;
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 t{};
    t.dwSize = sizeof t;
    for (BOOL more = snap != INVALID_HANDLE_VALUE && Thread32First(snap, &t); more; more = Thread32Next(snap, &t)) n += t.th32OwnerProcessID == GetCurrentProcessId();
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    return n;
}

// What injecting could leave changed in the game.
struct Process {
    unsigned char swap[16];  // the start of wglSwapBuffers, which Gooseify hooks
    LONG_PTR proc;
    int threads;
    std::set<std::wstring> modules;

    explicit Process(HWND w) : proc(GetWindowLongPtrW(w, GWLP_WNDPROC)), threads(Threads()), modules(Modules()) {
        std::memcpy(swap, reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleW(L"opengl32.dll"), "wglSwapBuffers")), sizeof swap);
    }
};

void Report(const wchar_t* path, const Process& before, const Process& after) {
    FILE* f = _wfopen(path, L"w");
    if (!f) return;
    fprintf(f, "wglSwapBuffers: %s\n", std::memcmp(before.swap, after.swap, sizeof before.swap) ? "changed" : "as before");
    fprintf(f, "window procedure: %s\n", before.proc == after.proc ? "as before" : "changed");
    fprintf(f, "threads: %d, then %d\n", before.threads, after.threads);
    for (const auto& m : after.modules)
        if (!before.modules.count(m)) fprintf(f, "still loaded: %ls\n", m.c_str());
    fclose(f);
}

bool GooseifyIn() {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, (L"Local\\Gooseify." + std::to_wstring(GetCurrentProcessId())).c_str());
    if (m) CloseHandle(m);
    return m != nullptr;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, PWSTR report, int) {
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
    GLuint texture = 0;
    glGenTextures(1, &texture);

    int frame = 0, in = 0, out = 0;  // frames with Gooseify in, and since it left
    Process before(w);
    for (;; ++frame) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (frame == 60 && !GooseifyIn()) before = Process(w);  // the driver has loaded what it needs
        if (*report && frame > 60 && out <= 120) {
            if (GooseifyIn()) ++in, out = 0;
            else if (in) ++out;
            const LPARAM rightShift = 1 | (0x36 << 16);
            if (in == 60 && !out) PostMessageW(w, WM_KEYDOWN, VK_SHIFT, rightShift);
            if (in == 63 && !out) PostMessageW(w, WM_KEYUP, VK_SHIFT, rightShift | 0xC0000000LL);
            if (out == 120) Report(report, before, Process(w));  // two seconds: its threads are gone
        }
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.45f, 0.65f, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        SetUp(texture);
        const std::string settings = Settings();
        SwapBuffers(dc);
        if (Settings() != settings) return 3;
        Sleep(16);
    }
}
