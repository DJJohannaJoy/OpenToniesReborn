// Based on the ISO15693/SLIX listeners of Momentum firmware (GPL-3.0). Embedding them in an app
// and the prepared sources in vendor/ come from github.com/kamilio/flipper-zero-tonies-emulator
// (GPL-3.0). This folder is GPL-3.0.
#include "otr_engine.h"
#include "otr_sequence.h"
#include "vendor/iso15693_3_listener_i.h"
#include "vendor/slix_listener_i.h"
#include <nfc/protocols/nfc_listener_base.h>

OtrStats otr_stats;
struct OtrEngine {
    Nfc* nfc;
    Iso15693_3Listener* iso;
    SlixListener* slix;
    OtrTx* tx;
    bool exact, high_rate;
    uint8_t cmd;
};
static OtrEngine* active;

static NfcError otr_listener_tx(Nfc* nfc, const BitBuffer* b) {
    otr_stats.tx[active->cmd]++;
    const size_t n = bit_buffer_get_size_bytes(b);
    if(active->exact && active->high_rate && n <= 64) {
        while(furi_hal_nfc_timer_block_tx_is_running()) {
        }
        otr_tx_send(active->tx, bit_buffer_get_data(b), n);
        otr_stats.exact++;
        return NfcErrorNone;
    }
    otr_stats.normal++;
    return nfc_listener_tx(nfc, b);
}
#undef TAG
#define nfc_listener_tx otr_listener_tx
#include "vendor/iso15693_3_listener.inc"
#undef TAG
#include "vendor/iso15693_3_listener_i.inc"
#undef TAG
#include "vendor/slix_listener.inc"
#undef TAG
#include "vendor/slix_listener_i.inc"
#undef TAG
#undef nfc_listener_tx
#include "vendor/data_helpers.inc"

static NfcCommand otr_receive(NfcEvent event, void* ctx) {
    OtrEngine* e = ctx;
    if(event.type == NfcEventTypeRxEnd && bit_buffer_get_size_bytes(event.data.buffer) >= 4 &&
       iso13239_crc_check(Iso13239CrcTypeDefault, event.data.buffer)) {
        const uint8_t* d = bit_buffer_get_data(event.data.buffer);
        e->high_rate = d[0] & 0x02; // reader asks for the high data rate
        e->cmd = d[1];
        otr_stats.rx[e->cmd]++;
    }
    NfcGenericEvent g = {
        .protocol = NfcProtocolInvalid, .instance = e->nfc, .event_data = &event};
    return iso15693_3_listener_run(g, e->iso);
}
bool otr_engine_supported(const NfcDevice* dev) {
    const NfcProtocol p = nfc_device_get_protocol(dev);
    return p == NfcProtocolSlix || p == NfcProtocolIso15693_3;
}
OtrEngine* otr_engine_start(Nfc* nfc, const NfcDevice* dev, bool exact) {
    OtrEngine* e = malloc(sizeof(OtrEngine));
    memset(e, 0, sizeof(OtrEngine));
    memset(&otr_stats, 0, sizeof(otr_stats));
    e->nfc = nfc;
    e->exact = exact;
    e->tx = otr_tx_alloc();
    e->iso = iso15693_3_listener_alloc(
        nfc, (Iso15693_3Data*)nfc_device_get_data(dev, NfcProtocolIso15693_3));
    if(nfc_device_get_protocol(dev) == NfcProtocolSlix) {
        e->slix =
            slix_listener_alloc(e->iso, (SlixData*)nfc_device_get_data(dev, NfcProtocolSlix));
        iso15693_3_listener_set_callback(e->iso, slix_listener_run, e->slix);
    }
    active = e;
    nfc_start(nfc, otr_receive, e);
    return e;
}
void otr_engine_stop(OtrEngine* e) {
    nfc_stop(e->nfc);
    active = NULL;
    iso15693_3_listener_free(e->iso);
    if(e->slix) slix_listener_free(e->slix);
    otr_tx_free(e->tx);
    free(e);
}
