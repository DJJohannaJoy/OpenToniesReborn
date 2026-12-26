// Emulates a Tonie with the fixes built into the app, no firmware patch needed.
#pragma once
#include <nfc/nfc.h>
#include <nfc/nfc_device.h>

typedef struct {
    uint32_t rx[256], tx[256]; // per command byte: asked / answered
    uint32_t recovered; // lost RESET TO READY repaired
    uint32_t exact, normal; // answers sent with exact / firmware timing
} OtrStats;
extern OtrStats otr_stats;

typedef struct OtrEngine OtrEngine;
bool otr_engine_supported(const NfcDevice* dev);
OtrEngine* otr_engine_start(Nfc* nfc, const NfcDevice* dev, bool exact);
void otr_engine_stop(OtrEngine* e);
