#include "stdafx.h"
#include <windows.h>
#include <mmsystem.h>
#include "Window.h"
#include "Game.h"
#include "Dependencies/glew/include/GL/glew.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#pragma comment(lib, "winmm.lib")

namespace platform
{
namespace
{
GLFWwindow *window = nullptr;
const auto clockOrigin = std::chrono::steady_clock::now();
std::array<unsigned char, GLFW_KEY_LAST + 1> heldKeys{};
double scrollRemainder = 0;
bool isFullscreen = false;
GLFWmonitor *fullscreenMonitor = nullptr;
int fullscreenDesktopWidth = 0, fullscreenDesktopHeight = 0;

GLFWmonitor *ActiveMonitor()
{
    if (window)
    {
        if (auto *monitor = glfwGetWindowMonitor(window))
            return monitor;
    }
#ifdef _WIN32
    HMONITOR active = nullptr;
    if (window)
    {
        int x = 0, y = 0, width = 0, height = 0;
        glfwGetWindowPos(window, &x, &y);
        glfwGetWindowSize(window, &width, &height);
        const RECT bounds{x, y, x + width, y + height};
        active = MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST);
    }
    else
    {
        POINT cursor{};
        if (GetCursorPos(&cursor))
            active = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO nearest{sizeof(MONITORINFO)};
    if (active && GetMonitorInfoW(active, &nearest))
    {
        int count = 0;
        auto **monitors = glfwGetMonitors(&count);
        for (int i = 0; i < count; ++i)
        {
            int x = 0, y = 0;
            glfwGetMonitorPos(monitors[i], &x, &y);
            if (x == nearest.rcMonitor.left && y == nearest.rcMonitor.top)
                return monitors[i];
        }
    }
#endif
    return glfwGetPrimaryMonitor();
}

std::pair<int, int> Cursor()
{
    if (!window)
    {
        return {0, 0};
    }
    double x = 0, y = 0;
    int width = 0, height = 0, pixelsWide = 0, pixelsHigh = 0;
    glfwGetCursorPos(window, &x, &y);
    glfwGetWindowSize(window, &width, &height);
    glfwGetFramebufferSize(window, &pixelsWide, &pixelsHigh);
    return FramebufferCursor(x, y, width, height, pixelsWide, pixelsHigh);
}

void Key(GLFWwindow *, int key, int scancode, int action, int modifiers)
{
    // Ignore PrintScreen / Alt+PrintScreen (including raw Win32 scancodes 0x54 / 0x137) and repeat events.
    if (key < 0 || key > GLFW_KEY_LAST || action == GLFW_REPEAT || key == GLFW_KEY_PRINT_SCREEN ||
        scancode == 0x54 || scancode == 0x137)
    {
        return;
    }
    const auto cursor = Cursor();
    if (action == GLFW_PRESS && key == GLFW_KEY_ENTER && (modifiers & GLFW_MOD_ALT) != 0)
    {
        auto &prefs = tutorial::Game::Get().GetState().displayPreferences;
        prefs.fullscreen = !prefs.fullscreen;
        tutorial::Game::Get().ApplyDisplayPreferences(true);
        return;
    }
    if (action == GLFW_RELEASE)
    {
        // Use the character from key-down, even if Shift was released first.
        if (heldKeys[key])
        {
            const auto released = heldKeys[key];
            heldKeys[key] = 0;
            if (std::find(heldKeys.begin(), heldKeys.end(), released) == heldKeys.end())
            {
                tutorial::GameCallbacks::KeyUp(released, cursor.first, cursor.second);
            }
        }
        return;
    }
    // Ignore OS / window-manager chord keys (e.g. Win+Shift+S, Alt+Tab, Ctrl/Alt shortcuts).
    if ((modifiers & (GLFW_MOD_SUPER | GLFW_MOD_CONTROL | GLFW_MOD_ALT)) != 0)
    {
        return;
    }
    const auto character = GameKey(key, modifiers);
    if (character)
    {
        heldKeys[key] = character;
        tutorial::GameCallbacks::KeyDown(character, cursor.first, cursor.second);
    }
    else
    {
        tutorial::GameCallbacks::SpecialKeyDown(key, cursor.first, cursor.second);
    }
}

void Focus(GLFWwindow *, int focused)
{
    static bool inFocusCallback = false;
    if (inFocusCallback)
    {
        return;
    }
    inFocusCallback = true;
    if (!focused)
    {
        scrollRemainder = 0;
        // Cancel open weapon wheel / pointer drags before releasing held keys so 'q' never commits on focus loss.
        tutorial::GameCallbacks::MouseEntry(GLFW_FALSE);
        for (auto &key : heldKeys)
        {
            if (key)
            {
                tutorial::GameCallbacks::KeyUp(key, 0, 0);
                key = 0;
            }
        }
        auto &state = tutorial::Game::Get().GetState();
        std::fill(std::begin(state.pressedKeys), std::end(state.pressedKeys), false);
        state.interactionHeld = false;
        state.dialogueEnterHeld = false;
        state.weaponWheel.qHeld = false;
        state.mapDragging = false;
        state.ui.wardrobeDragging = false;
        state.StopMotion();
        SetCursorHidden(false);
    }
    inFocusCallback = false;
}

void Resize(GLFWwindow *, int width, int height)
{
    if (width > 0 && height > 0)
    {
        tutorial::GameCallbacks::Resize(width, height);
        const auto cursor = Cursor();
        tutorial::GameCallbacks::MouseMotion(cursor.first, cursor.second);
    }
}
} // namespace

unsigned char GameKey(int key, int modifiers)
{
    // These are gameplay controls, independent of IME composition. Shift affects
    // punctuation; letter keys remain WASD while Shift also maps to the sprint token.
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
    {
        return static_cast<unsigned char>('a' + key - GLFW_KEY_A);
    }
    if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
    {
        return static_cast<unsigned char>((modifiers & GLFW_MOD_SHIFT) ? ")!@#$%^&*("[key - GLFW_KEY_0]
                                                                       : '0' + key - GLFW_KEY_0);
    }
    switch (key)
    {
    case GLFW_KEY_ESCAPE:
        return 27;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
        return 13;
    case GLFW_KEY_TAB:
        return 9;
    case GLFW_KEY_BACKSPACE:
        return 8;
    case GLFW_KEY_SPACE:
        return ' ';
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
        return SprintKey;
    case GLFW_KEY_EQUAL:
        return modifiers & GLFW_MOD_SHIFT ? '+' : '=';
    case GLFW_KEY_MINUS:
        return modifiers & GLFW_MOD_SHIFT ? '_' : '-';
    case GLFW_KEY_LEFT_BRACKET:
        return modifiers & GLFW_MOD_SHIFT ? '{' : '[';
    case GLFW_KEY_RIGHT_BRACKET:
        return modifiers & GLFW_MOD_SHIFT ? '}' : ']';
    case GLFW_KEY_SLASH:
        return modifiers & GLFW_MOD_SHIFT ? '?' : '/';
    case GLFW_KEY_BACKSLASH:
        return modifiers & GLFW_MOD_SHIFT ? '|' : '\\';
    case GLFW_KEY_SEMICOLON:
        return modifiers & GLFW_MOD_SHIFT ? ':' : ';';
    case GLFW_KEY_APOSTROPHE:
        return modifiers & GLFW_MOD_SHIFT ? '"' : '\'';
    case GLFW_KEY_COMMA:
        return modifiers & GLFW_MOD_SHIFT ? '<' : ',';
    case GLFW_KEY_PERIOD:
        return modifiers & GLFW_MOD_SHIFT ? '>' : '.';
    case GLFW_KEY_GRAVE_ACCENT:
        return modifiers & GLFW_MOD_SHIFT ? '~' : '`';
    case GLFW_KEY_KP_ADD:
        return '+';
    case GLFW_KEY_KP_SUBTRACT:
        return '-';
    default:
        return 0;
    }
}

std::pair<int, int> FramebufferCursor(double x, double y, int windowWidth, int windowHeight,
                                      int framebufferWidth, int framebufferHeight)
{
    return {int(std::floor(x * framebufferWidth / (std::max)(1, windowWidth))),
            int(std::floor(y * framebufferHeight / (std::max)(1, windowHeight)))};
}

bool Initialize(const char *title, int width, int height, bool visible)
{
    glfwSetErrorCallback(
        [](int code, const char *message) { std::fprintf(stderr, "GLFW error %d: %s\n", code, message); });
    if (!glfwInit())
    {
        return false;
    }
    glfwDefaultWindowHints();
    // The renderer uses matrix stacks, GL_QUADS and compatibility GLSL. Do not
    // request a core or forward-compatible context. As with GLUT, let the driver
    // expose its highest backwards-compatible version and keep renderer fallbacks.
    glfwWindowHint(GLFW_RED_BITS, 8);
    glfwWindowHint(GLFW_GREEN_BITS, 8);
    glfwWindowHint(GLFW_BLUE_BITS, 8);
    glfwWindowHint(GLFW_ALPHA_BITS, 8);
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHint(GLFW_STENCIL_BITS, 0);
    glfwWindowHint(GLFW_SAMPLES, 0); // The renderer already owns the MSAA FBO.
    glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE); // Avoid tearing down fullscreen mode during OS PrintScreen / Snipping Tool.
    glfwWindowHint(GLFW_VISIBLE, visible ? GLFW_TRUE : GLFW_FALSE);
    auto *monitor = ActiveMonitor();
    const bool automatic = width <= 0 || height <= 0;
    if (automatic)
    {
        const auto *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
        const auto size = mode ? AutomaticWindowSize(mode->width, mode->height) : std::make_pair(960, 540);
        width = size.first;
        height = size.second;
    }
    window = glfwCreateWindow(width, height, title, nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        return false;
    }
    if (automatic && monitor)
    {
        int x, y, w, h;
        glfwGetMonitorWorkarea(monitor, &x, &y, &w, &h);
        glfwSetWindowPos(window, x + (w - width) / 2, y + (h - height) / 2);
    }
    glfwMakeContextCurrent(window);
    // Preserve the existing CPU 60 Hz scheduler without a second vsync wait.
    glfwSwapInterval(0);
    const GLenum status = glewInit();
    if (status != GLEW_OK)
    {
        std::fprintf(stderr, "GLEW initialization failed: %s\n", glewGetErrorString(status));
        Shutdown();
        return false;
    }
    while (glGetError() != GL_NO_ERROR)
    {
    }
    heldKeys.fill(0);
    scrollRemainder = 0;
    return true;
}

void InstallCallbacks()
{
    glfwSetKeyCallback(window, Key);
    glfwSetWindowFocusCallback(window, Focus);
    glfwSetFramebufferSizeCallback(window, Resize);
    glfwSetCursorPosCallback(window, [](GLFWwindow *, double, double) {
        const auto cursor = Cursor();
        tutorial::GameCallbacks::MouseMotion(cursor.first, cursor.second);
    });
    glfwSetCursorEnterCallback(
        window, [](GLFWwindow *, int entered) { tutorial::GameCallbacks::MouseEntry(entered); });
    glfwSetMouseButtonCallback(window, [](GLFWwindow *, int button, int action, int) {
        const auto cursor = Cursor();
        tutorial::GameCallbacks::MouseButton(button, action, cursor.first, cursor.second);
    });
    glfwSetScrollCallback(window, [](GLFWwindow *, double, double yOffset) {
        // Preserve one zoom step per wheel notch; retain fractional trackpad input.
        scrollRemainder += (std::max)(-8.0, (std::min)(8.0, yOffset));
        const int steps = int(scrollRemainder);
        if (steps)
        {
            scrollRemainder -= steps;
            const auto cursor = Cursor();
            tutorial::Game::Get().MouseWheel(steps, cursor.first, cursor.second);
        }
    });
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    Resize(window, width, height);
}

void Run()
{
    InstallCallbacks();
    // GLFW's Win32 event wait uses millisecond OS timeouts. Match GLUT's timer
    // precision and restore it on exit; otherwise a 16 ms timeout may take 31 ms.
    struct TimerResolution
    {
        bool active = timeBeginPeriod(1) == TIMERR_NOERROR;
        ~TimerResolution()
        {
            if (active)
            {
                timeEndPeriod(1);
            }
        }
    } timerResolution;
    while (!glfwWindowShouldClose(window))
    {
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED))
        {
            glfwWaitEventsTimeout(.016);
            continue;
        }
        const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
        if (!focused)
        {
            // Pace background/unfocused frames to ~60Hz so OS overlays (e.g. Windows 11 PrintScreen / Snipping Tool)
            // never contend with an unthrottled 800+ FPS OpenGL swapchain loop.
            glfwWaitEventsTimeout(.016);
        }
        else
        {
            glfwPollEvents();
        }
        if (glfwWindowShouldClose(window))
        {
            break;
        }
        tutorial::GameCallbacks::Tick(0);
        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        if (!glfwGetWindowAttrib(window, GLFW_ICONIFIED) && fbW > 0 && fbH > 0)
        {
            if (glfwGetCurrentContext() != window)
            {
                glfwMakeContextCurrent(window);
            }
            if (glfwGetCurrentContext() == window)
            {
                tutorial::GameCallbacks::Draw();
            }
        }
    }
}

void Shutdown()
{
    if (window)
    {
        glfwDestroyWindow(window);
        window = nullptr;
    }
    fullscreenMonitor = nullptr;
    isFullscreen = false;
    glfwTerminate();
}
void RequestClose()
{
    if (window)
    {
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
}
void SwapBuffers()
{
    if (window)
    {
        glfwSwapBuffers(window);
    }
}
void SetCursorHidden(bool hidden)
{
    if (window)
    {
        const int mode =
            hidden && glfwGetWindowAttrib(window, GLFW_FOCUSED) ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL;
        if (glfwGetInputMode(window, GLFW_CURSOR) != mode)
        {
            glfwSetInputMode(window, GLFW_CURSOR, mode);
        }
    }
}
std::pair<int, int> MonitorSize()
{
    if (!window)
        return {3840, 2160};
    auto *monitor = ActiveMonitor();
    if (monitor && monitor == fullscreenMonitor)
        return {fullscreenDesktopWidth, fullscreenDesktopHeight};
    const auto *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    return mode ? std::make_pair(mode->width, mode->height) : std::make_pair(3840, 2160);
}
std::pair<int, int> AutomaticWindowSize(int monitorWidth, int monitorHeight)
{
    return {(std::max)(1, monitorWidth / 2), (std::max)(1, monitorHeight / 2)};
}
int NextResolutionIndex(int current, int direction, int monitorWidth, int monitorHeight)
{
    const int count = int(kResolutionOptions.size()) + 1;
    current = std::clamp(current, -1, count - 2);
    for (int tries = 0; tries < count; ++tries)
    {
        current = (current + 1 + (direction < 0 ? -1 : 1) + count) % count - 1;
        if (current < 0)
            return current;
        const auto &option = kResolutionOptions[size_t(current)];
        if (option.width <= monitorWidth && option.height <= monitorHeight)
            return current;
    }
    return -1;
}
bool ApplyDisplayMode(int width, int height, bool fullscreen)
{
    const auto [monitorWidth, monitorHeight] = MonitorSize();
    if (width <= 0 || height <= 0)
    {
        const auto size = fullscreen ? std::make_pair(monitorWidth, monitorHeight)
                                     : AutomaticWindowSize(monitorWidth, monitorHeight);
        width = size.first;
        height = size.second;
    }
    width = std::clamp(width, 1, monitorWidth);
    height = std::clamp(height, 1, monitorHeight);
    isFullscreen = fullscreen;
    if (!window || !glfwGetWindowAttrib(window, GLFW_VISIBLE))
    {
        tutorial::Game::Get().Resize(width, height);
        return true;
    }
    auto *monitor = ActiveMonitor();
    const auto *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (fullscreen && mode)
    {
        // Use borderless fullscreen on Windows instead of exclusive monitor takeover so OS PrintScreen /
        // Snipping Tool / Alt-Tab overlays never tear down the WGL swapchain or trigger GPU driver crashes.
        fullscreenMonitor = monitor;
        fullscreenDesktopWidth = monitorWidth;
        fullscreenDesktopHeight = monitorHeight;
        int mx = 0, my = 0;
        glfwGetMonitorPos(monitor, &mx, &my);
        glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_FALSE);
        glfwSetWindowMonitor(window, nullptr, mx, my, monitorWidth, monitorHeight, 0);
    }
    else
    {
        int x = 0, y = 0, workWidth = monitorWidth, workHeight = monitorHeight;
        if (monitor)
            glfwGetMonitorWorkarea(monitor, &x, &y, &workWidth, &workHeight);
        if (fullscreenMonitor)
        {
            workWidth = monitorWidth;
            workHeight = monitorHeight;
        }
        int left = x + (workWidth - width) / 2, top = y + (workHeight - height) / 2;
        if (!fullscreenMonitor)
        {
            glfwGetWindowPos(window, &left, &top);
            left = std::clamp(left, x, x + (std::max)(0, workWidth - width));
            top = std::clamp(top, y, y + (std::max)(0, workHeight - height));
        }
        glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_TRUE);
        glfwSetWindowMonitor(window, nullptr, left, top, width, height, 0);
        fullscreenMonitor = nullptr;
    }
    int fbW = 0, fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    tutorial::GameCallbacks::Resize(fbW > 0 ? fbW : width, fbH > 0 ? fbH : height);
    return true;
}
bool IsFullscreen()
{
    if (window && glfwGetWindowAttrib(window, GLFW_VISIBLE))
    {
        return isFullscreen || glfwGetWindowMonitor(window) != nullptr;
    }
    return isFullscreen;
}
int ElapsedMilliseconds()
{
    // Available to CPU-only simulation/tests before GLFW initialization, too.
    return int(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - clockOrigin)
            .count());
}
GLFWwindow *Window()
{
    return window;
}
} // namespace platform
