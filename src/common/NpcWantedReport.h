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
#include <cstring>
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

struct DescSummary {
    uint8_t  pedValid   = 0; // report[0x10 + 0x5E]
    uint8_t  pedFlag30  = 0; // report[0x10 + 0x30]
    uint8_t  pedExtra5C = 0; // report[0x10 + 0x5C]
    uint8_t  pedExtra5D = 0; // report[0x10 + 0x5D]
    uint32_t pedOutfit  = 0; // *(uint32_t*)(report + 0x10 + 0x08)
    uint32_t pedIdent   = 0; // *(uint32_t*)(report + 0x10 + 0x20)
    uint8_t  vehFlags   = 0; // report[0x70 + 0x40] (bit0=model/color, bit1=plate)
};

// Build and submit a Blue Search Circle CCrimeReport targeting a non-player NPC.
inline bool SubmitBlueCircleReportWithNpcDesc(
        const Api& api, void* pedObj, void* c4a, int stars,
        bool attachDesc, int* outDelta = nullptr, DescSummary* outDesc = nullptr) {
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
        // Capture full suspect ped (+0x10) and vehicle (+0x70, including license plate) appearance description.
        api.capturePedDesc(report + 0x10, pedObj, 0, 1, 1);
        api.captureVehDesc(report + 0x70, pedObj, 0);
        if (outDesc) {
            outDesc->pedValid   = report[0x10 + 0x5E];
            outDesc->pedFlag30  = report[0x10 + 0x30];
            outDesc->pedExtra5C = report[0x10 + 0x5C];
            outDesc->pedExtra5D = report[0x10 + 0x5D];
            std::memcpy(&outDesc->pedOutfit, report + 0x10 + 0x08, sizeof(uint32_t));
            std::memcpy(&outDesc->pedIdent,  report + 0x10 + 0x20, sizeof(uint32_t));
            outDesc->vehFlags   = report[0x70 + 0x40];
        }
    }

    api.reportFin(report);
    api.reportCrime(report, nullptr);
    return true;
}

// Submit a 0-score follow-up CCrimeReport with a distinct crimeHash once CLawIncident
// exists so ApplyPedDesc (0x14113F060) executes all ped-trait incident updates/broadcasts
// (which early-exit on Report #1 before CLawIncident is created) without changing stars.
inline bool SubmitDescriptionSyncReport(
        const Api& api, void* pedObj, void* c4a, uint32_t syncCrimeHash,
        DescSummary* outDesc = nullptr) {
    if (!pedObj || !c4a || syncCrimeHash == 0u || !api.reportInit ||
        !api.reportSetup || !api.capturePedDesc || !api.captureVehDesc ||
        !api.reportFin || !api.reportCrime) {
        return false;
    }
    alignas(16) uint8_t report[0x200] = {};
    api.reportInit(report);
    api.reportSetup(report, syncCrimeHash, pedObj, nullptr, nullptr, nullptr);
    report[0x15C] = 5;
    *reinterpret_cast<int8_t*>(report + 0x15E) = 1;
    *reinterpret_cast<uint64_t*>(report + 0xE0) |= 0x8ULL;
    *reinterpret_cast<uint16_t*>(report + 0x158) = 0u; // 0 wanted score delta
    api.capturePedDesc(report + 0x10, pedObj, 0, 1, 1);
    api.captureVehDesc(report + 0x70, pedObj, 0);
    if (outDesc) {
        outDesc->pedValid   = report[0x10 + 0x5E];
        outDesc->pedFlag30  = report[0x10 + 0x30];
        outDesc->pedExtra5C = report[0x10 + 0x5C];
        outDesc->pedExtra5D = report[0x10 + 0x5D];
        std::memcpy(&outDesc->pedOutfit, report + 0x10 + 0x08, sizeof(uint32_t));
        std::memcpy(&outDesc->pedIdent,  report + 0x10 + 0x20, sizeof(uint32_t));
        outDesc->vehFlags   = report[0x70 + 0x40];
    }
    api.reportFin(report);
    api.reportCrime(report, nullptr);
    return true;
}

} // namespace npc_wanted_report

