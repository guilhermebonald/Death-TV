#pragma once

#include <stdint.h>

#include "ir_database.h"

// Emisor IR de fabrica de la Cardputer ADV: GPIO44 (m5-docs, pinmap "IR TX").
// La ADV no trae demodulador. IRrecv queda enlazado pero no se activa,
// para no ocupar el Grove (GPIO1) ni robar tiempo al teclado.

void ir_begin();
bool ir_send(const IrKey& key);
bool ir_send_raw(const uint16_t* timings, uint16_t count, uint16_t khz);

// Texto corto del codigo que se va a emitir (direccion / comando / trama).
void ir_format(const IrKey& key, char* out, int cap);

// TV-B-Gone power codes (src/ir_tvbgone.inc). Index 0..ir_tbg_count()-1.
// ir_tbg_na/eu give the table order for North America and Europe.
int ir_tbg_count();
int ir_tbg_na_count();
int ir_tbg_eu_count();
int ir_tbg_na(int n);
int ir_tbg_eu(int n);
bool ir_send_tbg(int index);
// True when the TV-B-Gone code is the same signal as the catalog key, or as
// another TV-B-Gone code. Codes whose protocol is unknown never match.
bool ir_tbg_same(int index, const IrKey& key);
bool ir_tbg_same_tbg(int a, int b);
void ir_tbg_label(int index, char* out, int cap);
