#include "offsets.h"

#include "And64InlineHook.hpp"
#include "imgui.h"
#include "imgui_impl_opengl3.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "StandRiseESP", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "StandRiseESP", __VA_ARGS__)

namespace {

struct Vec3 {
    float x, y, z;
};

struct Vec2 {
    float x, y;
};

struct UnityTouch {
    int32_t fingerId;
    Vec2 position;
    Vec2 rawPosition;
    Vec2 positionDelta;
    float timeDelta;
    int32_t tapCount;
    int32_t phase; // 0=Began, 1=Moved, 2=Stationary, 3=Ended, 4=Canceled
    int32_t type;
    float pressure;
    float maxPressure;
    float radius;
    float radiusVariance;
    float altitudeAngle;
    float azimuthAngle;
};

constexpr int kBoneCount = 17;
constexpr int kSkeletonLinks[][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 4},
    {2, 5}, {5, 6}, {6, 7},
    {2, 8}, {8, 9}, {9, 10},
    {4, 11}, {11, 12}, {12, 13},
    {4, 14}, {14, 15}, {15, 16}
};

struct EspPlayer {
    uint8_t team = 0;
    int32_t health = -1;
    float distance = -1.0f;
    uint32_t boneMask = 0;
    float minX = 0, minY = 0, maxX = 0, maxY = 0;
    float boneX[kBoneCount]{};
    float boneY[kBoneCount]{};
    std::string name;
};

struct FrameSnapshot {
    int screenW = 0;
    int screenH = 0;
    uint8_t localTeam = 0;
    std::vector<EspPlayer> players;
};

struct EspSettings {
    bool showMenu = false;
    bool showBox = true;
    bool showSkeleton = true;
    bool showHealth = true;
    bool showNameDist = true;
    bool teamCheck = true;
};

EspSettings gSettings;
std::mutex gMutex;
FrameSnapshot gSnapshot;

std::atomic<bool> gTouchDown{false};
std::atomic<float> gTouchX{0.0f};
std::atomic<float> gTouchY{0.0f};

uintptr_t gIl2CppBase = 0;

using FnLateUpdate = void (*)(void*, const void*);
using FnWorldToScreen = Vec3 (*)(void*, Vec3, const void*);
using FnGetPosition = Vec3 (*)(void*, const void*);
using FnScreenDim = int32_t (*)(const void*);
using FnGetTouchCount = int32_t (*)(const void*);
using FnGetTouch = UnityTouch (*)(int32_t, const void*);
using FnEglSwapBuffers = EGLBoolean (*)(EGLDisplay, EGLSurface);

FnLateUpdate gOrigLateUpdate = nullptr;
FnEglSwapBuffers gOrigEglSwapBuffers = nullptr;

bool IsValidPtr(uintptr_t p) {
    return p >= 0x10000ULL && p <= 0x0000FFFFFFFFFFFFULL;
}

template <typename T>
bool SafeRead(uintptr_t addr, T& out) {
    if (!IsValidPtr(addr)) return false;
    out = *reinterpret_cast<const T*>(addr);
    return true;
}

bool SafeReadPtr(uintptr_t addr, uintptr_t& out) {
    uintptr_t v = 0;
    if (!SafeRead(addr, v) || !IsValidPtr(v)) return false;
    out = v;
    return true;
}

std::string ReadIl2CppString(uintptr_t strPtr, size_t maxChars = 24) {
    if (!IsValidPtr(strPtr)) return {};
    int32_t len = 0;
    if (!SafeRead(strPtr + offsets::kStringLength, len) || len <= 0 || len > 128) return {};
    size_t n = std::min(static_cast<size_t>(len), maxChars);
    const uint16_t* chars = reinterpret_cast<const uint16_t*>(strPtr + offsets::kStringChars);
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        uint16_t ch = chars[i];
        if (ch == 0) break;
        if (ch < 0x80) {
            out.push_back(static_cast<char>(ch));
        } else if (ch < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        }
    }
    return out;
}

int32_t ReadPhotonHealth(uintptr_t photonPtr) {
    uintptr_t propsPtr = 0;
    if (!SafeReadPtr(photonPtr + offsets::kPhotonPlayerCustomProperties, propsPtr)) return -1;
    int32_t count = 0;
    uintptr_t entriesPtr = 0;
    if (!SafeRead(propsPtr + offsets::kDictCount, count) ||
        !SafeReadPtr(propsPtr + offsets::kDictEntries, entriesPtr)) {
        return -1;
    }
    if (count <= 0 || count > 64) return -1;
    int32_t arrLen = 0;
    if (!SafeRead(entriesPtr + offsets::kIl2CppArrayLen, arrLen) || arrLen <= 0) return -1;
    int32_t limit = std::min(arrLen, 64);
    for (int32_t i = 0; i < limit; ++i) {
        uintptr_t entry = entriesPtr + offsets::kIl2CppArrayData + i * offsets::kDictEntrySize;
        int32_t hash = -1;
        if (!SafeRead(entry, hash) || hash < 0) continue;
        uintptr_t keyPtr = 0, valPtr = 0;
        if (!SafeReadPtr(entry + 0x8, keyPtr) || !SafeReadPtr(entry + 0x10, valPtr)) continue;
        if (ReadIl2CppString(keyPtr, 16) == "health") {
            int32_t hp = -1;
            if (SafeRead(valPtr + offsets::kBoxedIntValue, hp) && hp >= 0 && hp <= 1000) {
                return hp;
            }
            return -1;
        }
    }
    return -1;
}

uintptr_t FindSelfModuleBase(const char* name) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[512];
    uintptr_t base = 0;
    while (fgets(line, sizeof(line), f)) {
        if (!strstr(line, name)) continue;
        uintptr_t start = 0;
        if (sscanf(line, "%lx-", &start) == 1) {
            if (base == 0 || start < base) base = start;
        }
    }
    fclose(f);
    return base;
}

void HookedLateUpdate(void* __this, const void* method) {
    if (gOrigLateUpdate) {
        gOrigLateUpdate(__this, method);
    }
    if (!gIl2CppBase) return;

    auto fnW2S = reinterpret_cast<FnWorldToScreen>(gIl2CppBase + offsets::kCameraWorldToScreenPointRva);
    auto fnGetPos = reinterpret_cast<FnGetPosition>(gIl2CppBase + offsets::kTransformGetPositionRva);
    auto fnWidth = reinterpret_cast<FnScreenDim>(gIl2CppBase + offsets::kScreenGetWidthRva);
    auto fnHeight = reinterpret_cast<FnScreenDim>(gIl2CppBase + offsets::kScreenGetHeightRva);
    auto fnTouchCount = reinterpret_cast<FnGetTouchCount>(gIl2CppBase + offsets::kInputGetTouchCountRva);
    auto fnGetTouch = reinterpret_cast<FnGetTouch>(gIl2CppBase + offsets::kInputGetTouchRva);

    int screenW = fnWidth(nullptr);
    int screenH = fnHeight(nullptr);
    if (screenW <= 0 || screenH <= 0) return;

    // Poll primary touch on MainThread for ImGui controls
    int32_t tc = fnTouchCount(nullptr);
    if (tc > 0) {
        UnityTouch t = fnGetTouch(0, nullptr);
        gTouchX.store(t.position.x);
        gTouchY.store(static_cast<float>(screenH) - t.position.y);
        gTouchDown.store(t.phase == 0 || t.phase == 1 || t.phase == 2);
    } else {
        gTouchDown.store(false);
    }

    uintptr_t camKlass = 0, camStatic = 0, playerMainCam = 0;
    if (!SafeReadPtr(gIl2CppBase + offsets::kPlayerMainCameraTypeInfoRva, camKlass) ||
        !SafeReadPtr(camKlass + offsets::kIl2CppClassStaticFields, camStatic) ||
        !SafeReadPtr(camStatic + offsets::kPlayerMainCameraInstance, playerMainCam)) {
        return;
    }

    uintptr_t localPlayer = 0;
    uintptr_t unityCam = 0;
    SafeReadPtr(playerMainCam + offsets::kPlayerMainCameraLocalPlayer, localPlayer);
    if (localPlayer != 0 && reinterpret_cast<uintptr_t>(__this) != localPlayer) {
        return;
    }
    if (!SafeReadPtr(playerMainCam + offsets::kPlayerMainCameraUnityCamera, unityCam)) {
        return;
    }

    uint8_t localTeam = 0;
    Vec3 localPos{0, 0, 0};
    bool hasLocalPos = false;
    if (IsValidPtr(localPlayer)) {
        SafeRead(localPlayer + offsets::kPlayerTeam, localTeam);
        uintptr_t localBiped = 0, localHeadTf = 0;
        if (SafeReadPtr(localPlayer + offsets::kPlayerCharacterBiped, localBiped) &&
            SafeReadPtr(localBiped + offsets::kBipedHead, localHeadTf)) {
            localPos = fnGetPos(reinterpret_cast<void*>(localHeadTf), nullptr);
            hasLocalPos = std::isfinite(localPos.x) && std::isfinite(localPos.y) && std::isfinite(localPos.z);
        }
    }

    uintptr_t pmKlass = 0, lazyKlass = 0, pmStatic = 0, playerManager = 0;
    uintptr_t hashSet = 0, slotsArr = 0;
    int32_t lastIndex = 0;
    if (!SafeReadPtr(gIl2CppBase + offsets::kPlayerManagerTypeInfoRva, pmKlass) ||
        !SafeReadPtr(pmKlass + offsets::kIl2CppClassParent, lazyKlass) ||
        !SafeReadPtr(lazyKlass + offsets::kIl2CppClassStaticFields, pmStatic) ||
        !SafeReadPtr(pmStatic + offsets::kLazySingletonInstance, playerManager) ||
        !SafeReadPtr(playerManager + offsets::kPlayerManagerHashSet, hashSet) ||
        !SafeRead(hashSet + offsets::kHashSetLastIndex, lastIndex) ||
        !SafeReadPtr(hashSet + offsets::kHashSetSlots, slotsArr)) {
        return;
    }

    int32_t arrLen = 0;
    if (!SafeRead(slotsArr + offsets::kIl2CppArrayLen, arrLen) || arrLen <= 0 || lastIndex <= 0) {
        return;
    }

    constexpr std::array<uintptr_t, kBoneCount> kBoneOffsets = {
        offsets::kBipedHead,
        offsets::kBipedNeck,
        offsets::kBipedSpine2,
        offsets::kBipedSpine1,
        offsets::kBipedHip,
        offsets::kBipedLeftUpperarm,
        offsets::kBipedLeftForearm,
        offsets::kBipedLeftHand,
        offsets::kBipedRightUpperarm,
        offsets::kBipedRightForearm,
        offsets::kBipedRightHand,
        offsets::kBipedLeftThigh,
        offsets::kBipedLeftCalf,
        offsets::kBipedLeftFoot,
        offsets::kBipedRightThigh,
        offsets::kBipedRightCalf,
        offsets::kBipedRightFoot,
    };

    FrameSnapshot snap;
    snap.screenW = screenW;
    snap.screenH = screenH;
    snap.localTeam = localTeam;

    int32_t limit = std::min({lastIndex, arrLen, 64});
    for (int32_t i = 0; i < limit; ++i) {
        uintptr_t slot = slotsArr + offsets::kIl2CppArrayData + i * offsets::kHashSetSlotSize;
        int32_t hash = -1;
        uintptr_t playerPtr = 0;
        if (!SafeRead(slot, hash) || hash < 0) continue;
        if (!SafeReadPtr(slot + 0x8, playerPtr)) continue;
        if (playerPtr == localPlayer) continue;

        EspPlayer ep;
        SafeRead(playerPtr + offsets::kPlayerTeam, ep.team);
        if (ep.team == 3) continue; // Spectator

        uintptr_t photonPtr = 0;
        if (SafeReadPtr(playerPtr + offsets::kPlayerPhotonPlayer, photonPtr)) {
            ep.health = ReadPhotonHealth(photonPtr);
            uintptr_t namePtr = 0;
            if (SafeReadPtr(photonPtr + offsets::kPhotonPlayerName, namePtr)) {
                ep.name = ReadIl2CppString(namePtr, 16);
            }
        }

        uintptr_t bipedPtr = 0;
        if (!SafeReadPtr(playerPtr + offsets::kPlayerCharacterBiped, bipedPtr)) continue;

        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        int validBones = 0;
        bool haveRef = false;
        Vec3 refWorld{};

        for (int b = 0; b < kBoneCount; ++b) {
            uintptr_t tfPtr = 0;
            if (!SafeReadPtr(bipedPtr + kBoneOffsets[b], tfPtr)) continue;

            Vec3 wpos = fnGetPos(reinterpret_cast<void*>(tfPtr), nullptr);
            if (!std::isfinite(wpos.x) || !std::isfinite(wpos.y) || !std::isfinite(wpos.z)) continue;

            if (!haveRef) {
                refWorld = wpos;
                haveRef = true;
            }

            Vec3 spos = fnW2S(reinterpret_cast<void*>(unityCam), wpos, nullptr);
            if (!std::isfinite(spos.x) || !std::isfinite(spos.y) || !std::isfinite(spos.z)) continue;
            if (spos.z < 0.001f) continue;

            float ix = spos.x;
            float iy = static_cast<float>(screenH) - spos.y;
            ep.boneMask |= (1u << b);
            ep.boneX[b] = ix;
            ep.boneY[b] = iy;
            minX = std::min(minX, ix);
            minY = std::min(minY, iy);
            maxX = std::max(maxX, ix);
            maxY = std::max(maxY, iy);
            ++validBones;
        }

        if (validBones < 2) continue;

        float boxH = maxY - minY;
        float padY = std::max(6.0f, boxH * 0.08f);
        float padX = std::max(6.0f, boxH * 0.14f);
        ep.minX = minX - padX;
        ep.minY = minY - padY;
        ep.maxX = maxX + padX;
        ep.maxY = maxY + padY;

        if (hasLocalPos && haveRef) {
            float dx = localPos.x - refWorld.x;
            float dy = localPos.y - refWorld.y;
            float dz = localPos.z - refWorld.z;
            ep.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        snap.players.push_back(std::move(ep));
    }

    std::lock_guard<std::mutex> lk(gMutex);
    gSnapshot = std::move(snap);
}

EGLBoolean HookedEglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    static bool sImGuiInit = false;

    EGLint surfW = 0, surfH = 0;
    eglQuerySurface(dpy, surface, EGL_WIDTH, &surfW);
    eglQuerySurface(dpy, surface, EGL_HEIGHT, &surfH);

    if (!sImGuiInit && surfW > 0 && surfH > 0) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
        ImGui::GetStyle().ScaleAllSizes(1.4f);
        io.FontGlobalScale = 1.6f;
        ImGui_ImplOpenGL3_Init("#version 300 es");
        sImGuiInit = true;
        LOGI("ImGui OpenGL ES 3 initialized (%dx%d)", surfW, surfH);
    }

    if (sImGuiInit && surfW > 0 && surfH > 0) {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(static_cast<float>(surfW), static_cast<float>(surfH));
        io.AddMousePosEvent(gTouchX.load(), gTouchY.load());
        io.AddMouseButtonEvent(0, gTouchDown.load());

        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();

        // Compact floating toggle button
        ImGui::SetNextWindowPos(ImVec2(24.0f, 24.0f), ImGuiCond_FirstUseEver);
        ImGui::Begin("##EspBtn", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);
        if (ImGui::Button("ESP")) {
            gSettings.showMenu = !gSettings.showMenu;
        }
        ImGui::End();

        if (gSettings.showMenu) {
            ImGui::SetNextWindowPos(ImVec2(24.0f, 90.0f), ImGuiCond_FirstUseEver);
            ImGui::Begin("StandRise 1.0.0F5", &gSettings.showMenu, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::Checkbox("Box ESP", &gSettings.showBox);
            ImGui::Checkbox("Skeleton ESP", &gSettings.showSkeleton);
            ImGui::Checkbox("Health Bar", &gSettings.showHealth);
            ImGui::Checkbox("Name & Distance", &gSettings.showNameDist);
            ImGui::Checkbox("Team Check", &gSettings.teamCheck);
            ImGui::End();
        }

        FrameSnapshot snap;
        {
            std::lock_guard<std::mutex> lk(gMutex);
            snap = gSnapshot;
        }

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        for (const auto& p : snap.players) {
            if (gSettings.teamCheck && snap.localTeam != 0 && p.team == snap.localTeam) {
                continue;
            }
            bool isMate = (snap.localTeam != 0 && p.team == snap.localTeam);
            ImU32 boxCol = isMate ? IM_COL32(70, 180, 255, 255) : IM_COL32(255, 65, 65, 255);
            ImU32 skelCol = isMate ? IM_COL32(120, 220, 255, 255) : IM_COL32(0, 255, 190, 255);

            if (gSettings.showBox) {
                dl->AddRect(ImVec2(p.minX, p.minY), ImVec2(p.maxX, p.maxY), IM_COL32(0, 0, 0, 180), 0.0f, 0, 4.0f);
                dl->AddRect(ImVec2(p.minX, p.minY), ImVec2(p.maxX, p.maxY), boxCol, 0.0f, 0, 2.0f);
            }

            if (gSettings.showHealth && p.health >= 0) {
                float h = std::max(1.0f, p.maxY - p.minY);
                float frac = std::clamp(p.health / 100.0f, 0.0f, 1.0f);
                float bx = p.minX - 7.0f;
                dl->AddRectFilled(ImVec2(bx - 2.0f, p.minY - 1.0f), ImVec2(bx + 3.0f, p.maxY + 1.0f), IM_COL32(20, 20, 20, 180));
                ImU32 hpCol = IM_COL32(static_cast<int>(255 * (1.0f - frac)), static_cast<int>(255 * frac), 40, 255);
                dl->AddRectFilled(ImVec2(bx - 1.0f, p.maxY - h * frac), ImVec2(bx + 2.0f, p.maxY), hpCol);
            }

            if (gSettings.showNameDist) {
                char label[64];
                if (p.distance >= 0.0f) {
                    snprintf(label, sizeof(label), "%s [%.0fm]", p.name.empty() ? "Player" : p.name.c_str(), p.distance);
                } else {
                    snprintf(label, sizeof(label), "%s", p.name.empty() ? "Player" : p.name.c_str());
                }
                dl->AddText(ImVec2(p.minX + 1.0f, p.minY - 22.0f), IM_COL32(0, 0, 0, 200), label);
                dl->AddText(ImVec2(p.minX, p.minY - 23.0f), IM_COL32(255, 255, 255, 255), label);
            }

            if (gSettings.showSkeleton) {
                for (const auto& link : kSkeletonLinks) {
                    int a = link[0];
                    int b = link[1];
                    if ((p.boneMask & (1u << a)) != 0 && (p.boneMask & (1u << b)) != 0) {
                        dl->AddLine(ImVec2(p.boneX[a], p.boneY[a]), ImVec2(p.boneX[b], p.boneY[b]), skelCol, 2.0f);
                    }
                }
            }
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }

    return gOrigEglSwapBuffers(dpy, surface);
}

void InitThread() {
    LOGI("InitThread started");
    for (int i = 0; i < 60; ++i) {
        gIl2CppBase = FindSelfModuleBase("libil2cpp.so");
        if (gIl2CppBase != 0) break;
        usleep(250000);
    }
    if (gIl2CppBase == 0) {
        LOGE("libil2cpp.so not found");
        return;
    }
    LOGI("libil2cpp.so base: 0x%lx", static_cast<unsigned long>(gIl2CppBase));

    A64HookFunction(
        reinterpret_cast<void*>(gIl2CppBase + offsets::kPlayerControllerLateUpdateRva),
        reinterpret_cast<void*>(&HookedLateUpdate),
        reinterpret_cast<void**>(&gOrigLateUpdate));

    void* eglHandle = dlopen("libEGL.so", RTLD_NOLOAD);
    if (!eglHandle) eglHandle = dlopen("libEGL.so", RTLD_LAZY);
    if (eglHandle) {
        void* sym = dlsym(eglHandle, "eglSwapBuffers");
        if (sym) {
            A64HookFunction(
                sym,
                reinterpret_cast<void*>(&HookedEglSwapBuffers),
                reinterpret_cast<void**>(&gOrigEglSwapBuffers));
            LOGI("Hooked eglSwapBuffers");
        } else {
            LOGE("dlsym eglSwapBuffers failed");
        }
    } else {
        LOGE("dlopen libEGL.so failed");
    }
}

__attribute__((constructor))
void OnLoad() {
    std::thread(InitThread).detach();
}

} // namespace
