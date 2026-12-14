/*
Copyright 2022 Lee Taek Hee (Tech University of Korea)

This program is free software: you can redistribute it and/or modify
it under the terms of the What The Hell License. Do it plz.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY.
*/

#include "stdafx.h"
#include "Game.h"
#include "Hud.h"
#include "Renderer.h"
#include "Profiler.h"
#include "Monitoring/Monitor.h"
#include "Dependencies/glew/include/GL/glew.h"
#include "Window.h"
#include <cstdio>
#include <exception>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
// Request the discrete GPU (NVIDIA Optimus / AMD Switchable Graphics) on hybrid-GPU laptops.
extern "C"
{
    __declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

static LONG WINAPI LogUnhandledCrash(EXCEPTION_POINTERS *info)
{
    if (info && info->ExceptionRecord)
    {
        const DWORD code = info->ExceptionRecord->ExceptionCode;
        void *addr = info->ExceptionRecord->ExceptionAddress;
        HMODULE mod = nullptr;
        char modPath[MAX_PATH] = "unknown";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCSTR>(addr), &mod) &&
            mod)
        {
            GetModuleFileNameA(mod, modPath, MAX_PATH);
        }
        const auto offset = mod ? (reinterpret_cast<std::uintptr_t>(addr) - reinterpret_cast<std::uintptr_t>(mod)) : 0;
        std::fprintf(stderr, "FATAL SEH exception 0x%08lX at %p (module=%s +0x%llX)\n", code, addr, modPath,
                     static_cast<unsigned long long>(offset));
        FILE *f = nullptr;
        if (fopen_s(&f, "Logs/crash-last.txt", "wb") == 0 && f)
        {
            std::fprintf(f, "exception=0x%08lX\naddress=%p\nmodule=%s\noffset=0x%llX\n", code, addr, modPath,
                         static_cast<unsigned long long>(offset));
            std::fclose(f);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetUnhandledExceptionFilter(LogUnhandledCrash);
#endif
    profiling::InitializeConsoleOutput();
    using Clock = std::chrono::steady_clock;
    const auto started = Clock::now();
    const auto milliseconds = [](auto from, auto to) {
        return std::chrono::duration<double, std::milli>(to - from).count();
    };
    if (!platform::Initialize("헤일로 / 관문 인접 주거 구역 07", 0, 0))
    {
        return 1;
    }
    const auto contextReady = Clock::now();
    double renderResourcesMs = 0, worldMs = 0;
    try
    {
        tutorial::GameRenderer::Get().Initialize();
        const auto resourcesReady = Clock::now();
        renderResourcesMs = milliseconds(contextReady, resourcesReady);
        tutorial::Game::Get().StartNewGame();
        tutorial::Game::Get().LoadDisplayPreferences();
        tutorial::Game::Get().ApplyDisplayPreferences(false);
        tutorial::Hud::OpenMenu(tutorial::UiScreen::Title);
        worldMs = milliseconds(resourcesReady, Clock::now());
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr,
                     "게임 리소스 초기화 실패: %s\nResource/Runtime 캐시 및 Resource/UI/Export 배포 경로를 "
                     "확인하세요.\n",
                     error.what());
        tutorial::GameRenderer::Get().Shutdown();
        platform::Shutdown();
        return 1;
    }
    const auto monitorStarted = Clock::now();
    monitoring::GameMonitor::Get().Initialize();
    const auto ready = Clock::now();
    std::printf("{\"event\":\"startup_ready\",\"window_context_ms\":%.3f,\"render_resources_ms\":%.3f,"
                "\"world_ms\":%.3f,\"monitor_ms\":%.3f,\"total_ms\":%.3f}\n",
                milliseconds(started, contextReady), renderResourcesMs, worldMs,
                milliseconds(monitorStarted, ready), milliseconds(started, ready));
    int exitCode = 0;
    try
    {
        platform::Run();
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "실행 중 예외가 발생했습니다: %s\n", error.what());
        exitCode = 1;
    }
    tutorial::GameCallbacks::Shutdown();
    platform::Shutdown();
    monitoring::GameMonitor::Get().Shutdown();
    return exitCode;
}
