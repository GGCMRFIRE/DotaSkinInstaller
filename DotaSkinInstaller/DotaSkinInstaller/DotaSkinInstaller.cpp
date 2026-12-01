#include <windows.h>
#include <shlobj.h> 
#include <d3d11.h>
#include <dxgi.h>
#include <string>
#include <filesystem>
#include <fstream>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "stb_image.h" // Только подключаем, без макроса! (он в stb_impl.cpp)

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "shell32.lib")

// ID ресурсов (должны совпадать с resources.rc)
#define IDR_SF_ARCANA 101
#define IDR_PUDGE_ARCANA 102

namespace fs = std::filesystem;

// --- ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ ---
ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

ID3D11ShaderResourceView* g_LogoTexture = nullptr;
int g_LogoWidth = 0;
int g_LogoHeight = 0;

char g_PathInput[256] = "";
std::string g_StatusMessage = "System ready. Awaiting input...";
bool g_Success = false;

const char* skins[] = { "Shadow Fiend Arcana", "Pudge Arcana" };
int currentSkin = 0;

// --- ФУНКЦИЯ ВЫБОРА ПАПКИ ---
void SelectFolder() {
    BROWSEINFOA bi = { 0 };
    bi.lpszTitle = "Select Dota 2 'game/dota_russian' folder";
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);

    if (pidl != 0) {
        if (SHGetPathFromIDListA(pidl, g_PathInput)) {
            // Путь успешно получен
        }
        CoTaskMemFree(pidl);
    }
}

// --- ЗАГРУЗКА ЛОГОТИПА ---
bool LoadTextureFromFile(const char* filename, ID3D11Device* device, ID3D11ShaderResourceView** out_srv, int* out_width, int* out_height) {
    int image_width = 0, image_height = 0;
    unsigned char* image_data = stbi_load(filename, &image_width, &image_height, NULL, 4);
    if (image_data == NULL) return false;

    D3D11_TEXTURE2D_DESC desc;
    ZeroMemory(&desc, sizeof(desc));
    desc.Width = image_width; desc.Height = image_height;
    desc.MipLevels = 1; desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1; desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE; desc.CPUAccessFlags = 0;

    ID3D11Texture2D* pTexture = NULL;
    D3D11_SUBRESOURCE_DATA subResource;
    subResource.pSysMem = image_data;
    subResource.SysMemPitch = desc.Width * 4;
    subResource.SysMemSlicePitch = 0;
    device->CreateTexture2D(&desc, &subResource, &pTexture);

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
    ZeroMemory(&srvDesc, sizeof(srvDesc));
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = desc.MipLevels;
    srvDesc.Texture2D.MostDetailedMip = 0;
    device->CreateShaderResourceView(pTexture, &srvDesc, out_srv);
    pTexture->Release();

    *out_width = image_width; *out_height = image_height;
    stbi_image_free(image_data);
    return true;
}

// --- ЛОГИКА УСТАНОВКИ (ОБНОВЛЕНА) ---
void InstallMod() {
    int resId = (currentSkin == 0) ? IDR_SF_ARCANA : IDR_PUDGE_ARCANA;
    std::string resName = (currentSkin == 0) ? "Shadow Fiend Arcana" : "Pudge Arcana";

    fs::path dotaPath = std::string(g_PathInput);
    if (!fs::exists(dotaPath)) {
        g_StatusMessage = "ERROR: Folder not found!";
        g_Success = false;
        return;
    }

    // Ищем свободный слот (pak02, pak03 и т.д.), НЕ ТРОГАЯ pak01!
    int pakNumber = 2;
    fs::path targetFile;
    do {
        char filename[32];
        sprintf_s(filename, "pak%02d_dir.vpk", pakNumber); // ОБЯЗАТЕЛЬНО _dir
        targetFile = dotaPath / filename;
        pakNumber++;
    } while (fs::exists(targetFile) && pakNumber < 99);

    if (pakNumber >= 99) {
        g_StatusMessage = "ERROR: All 99 slots are full!";
        g_Success = false;
        return;
    }

    // Достаем ресурс из EXE
    HRSRC hRes = FindResource(NULL, MAKEINTRESOURCE(resId), RT_RCDATA);
    if (!hRes) {
        g_StatusMessage = "ERROR: Resource not found in EXE.";
        g_Success = false;
        return;
    }

    HGLOBAL hData = LoadResource(NULL, hRes);
    DWORD size = SizeofResource(NULL, hRes);
    void* pData = LockResource(hData);

    // Записываем файл
    std::ofstream outFile(targetFile, std::ios::binary);
    if (outFile.is_open()) {
        outFile.write((char*)pData, size);
        outFile.close();

        g_StatusMessage = "SUCCESS! Installed as " + targetFile.filename().string();
        g_Success = true;
    }
    else {
        g_StatusMessage = "ERROR: Failed to write file. Close Dota 2!";
        g_Success = false;
    }
}

// --- ОКОННАЯ ПРОЦЕДУРА И DIRECTX ---
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    switch (msg) {
    case WM_SIZE:
        if (g_pd3dDevice != NULL && wParam != SIZE_MINIMIZED) {
            if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = NULL; }
            g_pSwapChain->ResizeBuffers(0, (UINT)LOWORD(lParam), (UINT)HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            ID3D11Texture2D* pBackBuffer;
            g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
            g_pd3dDevice->CreateRenderTargetView(pBackBuffer, NULL, &g_mainRenderTargetView);
            pBackBuffer->Release();
        }
        return 0;
    case WM_SYSCOMMAND: if ((wParam & 0xfff0) == SC_KEYMENU) return 0; break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

int main() {
    CoInitialize(NULL);

    WNDCLASSEX wc = { sizeof(WNDCLASSEX), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandle(NULL), NULL, NULL, NULL, NULL, L"BypassLabsClass", NULL };
    RegisterClassEx(&wc);
    HWND hwnd = CreateWindow(wc.lpszClassName, L"Bypass Labs", WS_OVERLAPPEDWINDOW, 100, 100, 650, 450, NULL, NULL, wc.hInstance, NULL);

    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, NULL, &g_pd3dDeviceContext);

    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, NULL, &g_mainRenderTargetView);
    pBackBuffer->Release();

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    ImGui::StyleColorsDark();

    LoadTextureFromFile("logo.png", g_pd3dDevice, &g_LogoTexture, &g_LogoWidth, &g_LogoHeight);

    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_Button] = ImVec4(0.6f, 0.1f, 0.1f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.8f, 0.2f, 0.2f, 1.0f);

    MSG msg;
    ZeroMemory(&msg, sizeof(msg));
    while (msg.message != WM_QUIT) {
        if (PeekMessage(&msg, NULL, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessage(&msg); continue;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("##Main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize);

        ImGui::SetCursorPos(ImVec2(15, 15));
        if (g_LogoTexture) ImGui::Image((void*)g_LogoTexture, ImVec2(80, 80));

        ImGui::SetCursorPos(ImVec2(110, 25));
        ImGui::TextColored(ImVec4(0.8f, 0.1f, 0.1f, 1.0f), "BYPASS LABS");
        ImGui::SetCursorPos(ImVec2(110, 45));
        ImGui::Text("Dota 2 Skin Injection Module");

        ImGui::SetCursorPos(ImVec2(15, 120));
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::Text("Select Skin:");
        ImGui::SetNextItemWidth(300);
        ImGui::Combo("##skins", &currentSkin, skins, IM_ARRAYSIZE(skins));

        ImGui::Spacing();
        ImGui::Text("Target Directory (game/dota_russian):");

        ImGui::SetNextItemWidth(400);
        ImGui::InputText("##path", g_PathInput, IM_ARRAYSIZE(g_PathInput));
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(100, 0))) {
            SelectFolder();
        }

        ImGui::Spacing();
        ImGui::Spacing();
        if (ImGui::Button("INJECT SKIN", ImVec2(200, 40))) {
            InstallMod();
        }

        ImGui::Spacing();
        if (g_Success) ImGui::TextColored(ImVec4(0, 1, 0, 1), "%s", g_StatusMessage.c_str());
        else ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "%s", g_StatusMessage.c_str());

        ImGui::End();

        ImGui::Render();
        const float clear_color_with_alpha[4] = { 0.05f, 0.05f, 0.05f, 1.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, NULL);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_pSwapChain->Present(1, 0);
    }

    if (g_LogoTexture) g_LogoTexture->Release();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    DestroyWindow(hwnd);
    UnregisterClass(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
    return 0;
}
