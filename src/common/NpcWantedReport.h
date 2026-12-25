// ============================================================================
// NpcWantedReport.h — shared NPC Blue-Circle CCrimeReport builder
//
// Used by NpcCrimeReport, PoliceAiFix, ArrestNPC, and PursuitDispatch.
// Caller must have attached C4A+C40 to the non-player NPC and resolved APIs.
// ============================================================================
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include "FastMem.h"

namespace npc_wanted_report {

struct Api {
    void* (*reportInit)(void*);
    void* (*reportSetup)(void*, uint32_t, void*, void*, void*, void*);
    void  (*crimeDescHash)(uint32_t*, const uint32_t*);
    int   (*threshold)(int);
    void  (*capturePedDesc)(void*, void*, int, uint8_t, uint8_t);
    void  (*captureVehDesc)(void*, void*, int);
    void  (*reportFin)(void*);
    void  (*reportCrime)(void*, void*);
};

// Build and submit a Blue Search Circle CCrimeReport targeting a non-player NPC.
inline bool SubmitBlueCircleReportWithNpcDesc(
        const Api& api, void* pedObj, void* c4a, int stars,
        bool attachDesc, int* outDelta = nullptr) {
    if (!pedObj || !c4a || !api.reportInit || !api.crimeDescHash ||
        !api.reportSetup || !api.threshold || !api.capturePedDesc ||
        !api.captureVehDesc || !api.reportFin || !api.reportCrime) {
        return false;
    }

    alignas(16) uint8_t report[0x200] = {};
    api.reportInit(report);

    uint32_t desc[4] = { 0x1Eu, 0u, 0x8000u, 0u };
    uint32_t crimeHash = 0;
    api.crimeDescHash(&crimeHash, desc);

    api.reportSetup(report, crimeHash, pedObj, nullptr, nullptr, nullptr);

    report[0x15C] = 5;
    *reinterpret_cast<int8_t*>(report + 0x15E) = 1; // sets [inc+0xB25C]=1 so 0x141B9F510 allows on-foot unarmed recognition
    *reinterpret_cast<uint64_t*>(report + 0xE0) |= 0x8ULL; // blue circle only; no 0x40 spotted

    int targetScore = api.threshold(stars);
    if (targetScore < 100) targetScore = 100;
    int curScore = 0;
    fast_mem::SafeReadT(reinterpret_cast<uintptr_t>(c4a) + 0x5F28, curScore);
    int delta = targetScore - curScore;
    if (delta < 100) delta = 100;
    if (delta > 65535) delta = 65535;
    if (outDelta) *outDelta = delta;
    *reinterpret_cast<uint16_t*>(report + 0x158) = static_cast<uint16_t>(delta);

    if (attachDesc) {
        // Capture suspect ped (+0x10) and vehicle (+0x70) appearance description.
        api.capturePedDesc(report + 0x10, pedObj, 1, 1, 1);
        api.captureVehDesc(report + 0x70, pedObj, 1);
    }

    api.reportFin(report);
    api.reportCrime(report, nullptr);
    return true;
}

} // namespace npc_wanted_report

