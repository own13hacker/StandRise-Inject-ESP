#pragma once
#include <cstdint>

namespace offsets {

// ============================================================================
// Verified from StandRise 1.0.0F5 (arm64-v8a) RiseDump:
//   - script.json, dump.cs, il2cpp.h
// ============================================================================
constexpr uintptr_t kPlayerMainCameraTypeInfoRva    = 0x424AEE8;
constexpr uintptr_t kPlayerManagerTypeInfoRva       = 0x424AEF0;

constexpr uintptr_t kPlayerControllerLateUpdateRva  = 0x10F5F8C;
constexpr uintptr_t kCameraWorldToScreenPointRva    = 0x2DDC7AC;
constexpr uintptr_t kTransformGetPositionRva        = 0x2DE89C0;
constexpr uintptr_t kScreenGetWidthRva              = 0x2DD83D0;
constexpr uintptr_t kScreenGetHeightRva             = 0x2DD83F8;
constexpr uintptr_t kInputGetTouchCountRva          = 0x2E2A7C8;
constexpr uintptr_t kInputGetTouchRva               = 0x2E2A3B8;

// Il2CppClass layout (il2cpp.h, 64-bit)
constexpr uintptr_t kIl2CppClassParent       = 0x58;
constexpr uintptr_t kIl2CppClassStaticFields = 0xB8;

// LazySingleton<T>
constexpr uintptr_t kLazySingletonInstance   = 0x0;

// PlayerMainCamera
constexpr uintptr_t kPlayerMainCameraInstance    = 0x0;
constexpr uintptr_t kPlayerMainCameraUnityCamera = 0x18;
constexpr uintptr_t kPlayerMainCameraLocalPlayer = 0x40;

// PlayerManager
constexpr uintptr_t kPlayerManagerHashSet = 0x28;

// HashSet<T> (64-bit)
constexpr uintptr_t kHashSetSlots     = 0x18;
constexpr uintptr_t kHashSetLastIndex = 0x24;
constexpr uintptr_t kIl2CppArrayLen   = 0x18;
constexpr uintptr_t kIl2CppArrayData  = 0x20;
constexpr uintptr_t kHashSetSlotSize  = 0x10;

// PlayerController
constexpr uintptr_t kPlayerCharacterBiped = 0x30;
constexpr uintptr_t kPlayerTeam           = 0x59;
constexpr uintptr_t kPlayerPhotonPlayer   = 0x130;

// PhotonPlayer
constexpr uintptr_t kPhotonPlayerName             = 0x18;
constexpr uintptr_t kPhotonPlayerCustomProperties = 0x40;

// System.String
constexpr uintptr_t kStringLength = 0x10;
constexpr uintptr_t kStringChars  = 0x14;

// Dictionary<object, object> (Hashtable)
constexpr uintptr_t kDictEntries   = 0x18;
constexpr uintptr_t kDictCount     = 0x20;
constexpr uintptr_t kDictEntrySize = 0x18;
constexpr uintptr_t kBoxedIntValue = 0x10;

// BipedMap
constexpr uintptr_t kBipedHead          = 0x18;
constexpr uintptr_t kBipedNeck          = 0x20;
constexpr uintptr_t kBipedSpine1        = 0x28;
constexpr uintptr_t kBipedSpine2        = 0x30;
constexpr uintptr_t kBipedLeftUpperarm  = 0x40;
constexpr uintptr_t kBipedLeftForearm   = 0x48;
constexpr uintptr_t kBipedLeftHand      = 0x50;
constexpr uintptr_t kBipedRightUpperarm = 0x60;
constexpr uintptr_t kBipedRightForearm  = 0x68;
constexpr uintptr_t kBipedRightHand     = 0x70;
constexpr uintptr_t kBipedHip           = 0x78;
constexpr uintptr_t kBipedLeftThigh     = 0x80;
constexpr uintptr_t kBipedLeftCalf      = 0x88;
constexpr uintptr_t kBipedLeftFoot      = 0x90;
constexpr uintptr_t kBipedRightThigh    = 0x98;
constexpr uintptr_t kBipedRightCalf     = 0xA0;
constexpr uintptr_t kBipedRightFoot     = 0xA8;

} // namespace offsets
