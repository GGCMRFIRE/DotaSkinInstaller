#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <thread>
#include <atomic>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "MinHook.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

// --- ПЕРЕМЕННЫЕ ---
ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
bool g_initialized = false;
HWND g_hWnd = nullptr;
WNDPROC oWndProc = nullptr;

bool g_ShowMenu = true;

using Present_t = HRESULT(__stdcall*)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
Present_t oPresent = nullptr;

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// --- ЛОГИКА СКИНЧЕНДЖЕРА (ЗАГЛУШКА) ---
void ApplySkin() {
    uintptr_t clientBase = (uintptr_t)GetModuleHandleA("client.dll");
    constexpr uintptr_t dwEntityList = 0x65AA2D8;

    uintptr_t entitySystem = 0;
    __try { entitySystem = *(uintptr_t*)(clientBase + dwEntityList); }
    __except (1) { return; }
    if (!entitySystem) return;

    uintptr_t localHero = 0;

    // Ищем твоего героя
    for (int i = 1; i < 2000; i++) {
        uintptr_t chunk = 0;
        __try { chunk = *(uintptr_t*)(entitySystem + 0x8 * (i >> 9) + 0x10); }
        __except (1) { continue; }
        if (!chunk) continue;
        uintptr_t entity = 0;
        __try { entity = *(uintptr_t*)(chunk + 0x78 * (i & 0x1FF)); }
        __except (1) { continue; }
        if (!entity) continue;

        int hp = 0;
        __try { hp = *(int*)(entity + 0x14); }
        __except (1) { continue; }
        uint8_t team = 0;
        __try { team = *(uint8_t*)(entity + 0x3E7); }
        __except (1) { continue; }

        if (hp > 100 && team == 2) {
            localHero = entity;
            break;
        }
    }

    if (!localHero) {
        MessageBoxA(0, "Герой не найден", "Ошибка", MB_ICONERROR);
        return;
    }

    // Читаем старую модель
    int16_t oldModel = 0;
    __try { oldModel = *(int16_t*)(localHero + 0x32); }
    __except (1) { oldModel = -1; }

    // МЕНЯЕМ МОДЕЛЬ!
    // Записываем 806 (модель, которую мы нашли) вместо 803
    __try { *(int16_t*)(localHero + 0x32) = 806; }
    __except (1) {}

    // Выводим отчет
    char msg[256];
    sprintf_s(msg, "Модель изменена!\nБыло: %d\nСтало: 806\n\nПосмотри на героя в игре!", oldModel);
    MessageBoxA(0, msg, "УСПЕХ", MB_OK);
}
// --- WNDPROC ДЛЯ ПЕРЕХВАТА КЛАВИШ ---
LRESULT __stdcall WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN && wParam == VK_INSERT) {
        g_ShowMenu = !g_ShowMenu;
    }

    if (g_ShowMenu && ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    return CallWindowProc(oWndProc, hWnd, msg, wParam, lParam);
}

// --- ХУК ОТРИСОВКИ (PRESENT) ---
HRESULT __stdcall hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    if (!g_initialized) {
        if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&g_pd3dDevice))) {
            g_pd3dDevice->GetImmediateContext(&g_pd3dDeviceContext);
            DXGI_SWAP_CHAIN_DESC sd;
            pSwapChain->GetDesc(&sd);
            g_hWnd = sd.OutputWindow;

            ID3D11Texture2D* pBackBuffer;
            pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&pBackBuffer);
            g_pd3dDevice->CreateRenderTargetView(pBackBuffer, NULL, &g_mainRenderTargetView);
            pBackBuffer->Release();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO(); (void)io;
            ImGui_ImplWin32_Init(g_hWnd);
            ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

            oWndProc = (WNDPROC)SetWindowLongPtr(g_hWnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
            g_initialized = true;
        }
    }
    else {
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (g_ShowMenu) {
            ImGui::Begin("Dota 2 Skin Changer", &g_ShowMenu);
            ImGui::Text("Status: Connected (Injected)");
            ImGui::Separator();

            static int currentHero = 0;
            const char* heroes[] = { "Shadow Fiend", "Phantom Assassin", "Legion Commander", "Zeus" };
            ImGui::Combo("Hero", &currentHero, heroes, IM_ARRAYSIZE(heroes));

            static int currentSkin = 0;
            const char* skins[] = { "Arcana", "Immortal", "Default" };
            ImGui::Combo("Skin", &currentSkin, skins, IM_ARRAYSIZE(skins));

            ImGui::Separator();
            if (ImGui::Button("Apply Skin", ImVec2(-1, 30))) {
                ApplySkin();
            }
            ImGui::End();
        }

        ImGui::Render();
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, NULL);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }
    return oPresent(pSwapChain, SyncInterval, Flags);
}

// --- ИНИЦИАЛИЗАЦИЯ ХУКОВ (РУЧНОЙ ПЕРЕХВАТ VTABLE) ---
LRESULT CALLBACK DummyWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

bool InitializeHooks() {
    if (MH_Initialize() != MH_OK) return false;

    WNDCLASSEX wc = { sizeof(WNDCLASSEX), CS_CLASSDC, DummyWndProc, 0L, 0L, GetModuleHandle(NULL), NULL, NULL, NULL, NULL, L"DummyWindow", NULL };
    RegisterClassEx(&wc);
    HWND hWnd = CreateWindow(wc.lpszClassName, L"DX11 Dummy", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, wc.hInstance, NULL);

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;

    ID3D11Device* pDevice = nullptr;
    ID3D11DeviceContext* pContext = nullptr;
    IDXGISwapChain* pSwapChain = nullptr;

    if (FAILED(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &pSwapChain, &pDevice, NULL, &pContext))) {
        return false;
    }

    void** pVTable = *(void***)pSwapChain;
    void* pPresent = pVTable[8];

    if (MH_CreateHook(pPresent, &hkPresent, reinterpret_cast<LPVOID*>(&oPresent)) != MH_OK) return false;
    if (MH_EnableHook(pPresent) != MH_OK) return false;

    pSwapChain->Release();
    pDevice->Release();
    pContext->Release();
    DestroyWindow(hWnd);
    UnregisterClass(wc.lpszClassName, wc.hInstance);

    return true;
}

// --- ГЛАВНЫЙ ПОТОК DLL ---
DWORD WINAPI MainThread(LPVOID lpReserved) {
    while (!GetModuleHandleA("client.dll")) {
        Sleep(100);
    }
    Sleep(1000);

    if (InitializeHooks()) {
        MessageBoxA(0, "Хуки успешно установлены! Нажми Insert в игре.", "Успех", MB_OK);
    }
    else {
        MessageBoxA(0, "Ошибка установки хуков!", "Ошибка", MB_ICONERROR);
    }

    return 0;
}

// --- ТОЧКА ВХОДА ---
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, hModule, 0, nullptr);
    }
    return TRUE;
}