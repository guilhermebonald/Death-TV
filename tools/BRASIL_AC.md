# Brazilian AC brands -> IRremoteESP8266 v2.9.0 protocols

## Method

GitHub issue, discussion and code search found almost nothing for Brazilian brand names (Springer, Consul, Elgin, Komeco, Agratto and Philco have zero hits in crankyoldgit/IRremoteESP8266 and arendst/Tasmota). Most of the evidence below was produced by decoding real remote captures with the library itself:

- **Sources:** SmartIR (`smartHomeHub/SmartIR/codes/climate/*.json`, Broadlink base64 captures recorded from real remotes, with manufacturer and model) and Flipper-IRDB (`Lucaslhm/Flipper-IRDB/ACs/*`, raw captures).
- **Conversion:** each capture was converted to microsecond timings (`scripts/fetch_smartir.py`, `scripts/flipper_to_raw.py`).
- **Decoding:** the timings were replayed through `IRrecv::decode()` of the project's own IRremoteESP8266 **2.9.0** copy (`.pio/libdeps/.../IRremoteESP8266`), compiled as a host build with `-DUNIT_TEST` (`scripts/batch_decode.cpp`, binary `build/batch_decode.exe`). The decoder was run on an "off" capture plus 2 "cool" captures per file.
- **Results:** in `build/decoded.tsv` and `build/flipper_decoded.tsv`.
- **Sanity check:** known brands came back as expected (LG -> LG/LG2, Daikin -> DAIKIN*, Fujitsu -> FUJITSU_AC, Gree -> GREE), and decoded temperatures track the capture labels.

**Confidence**
- **high:** a real remote of that brand decodes with IRremoteESP8266, from our replay of a public capture or from a user report with IRremoteESP8266 or Tasmota.
- **medium:** OEM or manufacturer evidence, or a non-Brazilian model of the same brand.
- **low:** a guess. Do not use it for labels.

## Table

| Brand | Protocol(s) (decode_type_t) | Model / remote | Evidence | Confidence |
|---|---|---|---|---|
| Springer / Springer Midea | **COOLIX** | Split Hi Wall Maxiflex (B2 xx xx 24-bit Coolix frames; off = 0xB27BE0) | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/1360.json (decoded here) ; the Springer Midea manual names "Grupo Midea Carrier" as maker: https://www.midea.com/content/dam/midea-aem/br/climatizacao/hiwall/ar-condicionado-springer-midea-airvolution-inverter/Manual%20do%20usu%C3%A1rio%20(2).pdf | high (Maxiflex); medium for other Springer Midea lines |
| Midea (Brazil: Xtreme Save, Liva, AirVolution) | **COOLIX**, newer RG10/RG51 remotes **MIDEA** | Brazilian models not captured. Non-BR Midea: 12 SmartIR files -> COOLIX; RG10B(D1)/BGEFU1, RG51G5, MPPHB -> MIDEA | SmartIR 1380-1397 (decoded here) ; ir_Coolix.h / ir_Midea.h `Brand:` lists | medium |
| Carrier (Brazil, Midea Carrier) | **COOLIX** or **MIDEA** | Non-BR Carrier: 42LUVH025N-1 -> COOLIX; 40MAQB12B -> MIDEA; unknown model -> COOLIX. 42P250HX -> CARRIER_AC (the 32-bit one, not in our list). ir_Carrier.h lists Carrier/Surrey (Argentina) 619EGX / 53NGK009 -> CARRIER_AC64 | SmartIR 1160, 1163, 1164, 1165 (decoded here) ; Midea Carrier joint venture (manual above) | medium |
| Consul | **WHIRLPOOL_AC** (168-bit, model DG11J13A) | CBV12CBBNA / CBY12DBBNA (Brazilian Consul split) | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/1241.json (2 of 3 captures decoded; the other fails on noise) | high |
| Consul (other remote) | **none**: 9000/4500 header, 56-bit frame sent 3x (`18 00 00 00 01 00 19`), decodes UNKNOWN | unknown model | SmartIR 1240 (decoded here) | not covered |
| Brastemp | WHIRLPOOL_AC? (same company as Consul, Whirlpool S.A.) | none | no capture found | low (do not label) |
| Elgin | **COOLIX** and **ELECTRA_AC** (model-dependent) | HVQI12B2FB -> COOLIX; HVQI18B2IA -> ELECTRA_AC | SmartIR 2801, 2800 (decoded here). A UFCG thesis cloned an Elgin remote with IRremoteESP8266 as "NEC format", no AC protocol: https://dspace.sti.ufcg.edu.br/jspui/bitstream/riufcg/34706/1/IGOR%20ALVES%20DE%20SOUZA-MONOGRAFIA-CEEI-ENGENHARIA%20EL%c3%89TRICA%20%282023%29.pdf | high |
| LG (Dual Inverter) | **LG2** (remote AKB75215403), **LG** | S4-W12JA3AA Dual Inverter (LatAm model, user in issue #1008 confirms that IRac with model AKB75215403 or GE6711AR2853M works). Flipper LG R12AWN -> LG | https://github.com/crankyoldgit/IRremoteESP8266/issues/1008 ; ir_LG.h `Brand: LG, Model: S4-W12JA3AA A/C (LG2)` ; SmartIR 1060-1070 -> LG/LG2 | high |
| Samsung (WindFree, Digital Inverter) | **SAMSUNG_AC** | Flipper "Samsung_Wind-Free.ir", "Windfree/*" and AR13TYHZCWKN -> SAMSUNG_AC. ir_Samsung.h: AR09/AR12 models | https://github.com/Lucaslhm/Flipper-IRDB/tree/main/ACs/Samsung , https://github.com/Lucaslhm/Flipper-IRDB/tree/main/ACs/Windfree (decoded here) | high |
| Gree | **GREE** (some remotes **KELVINATOR** = YAPOF/YAP0F8) | YAW1F/YB1F2/YAA1FBF/YX1F...; 9 SmartIR Gree files -> GREE | ir_Gree.h, ir_Kelvinator.h `Brand:` lists ; SmartIR 1180-1191 (decoded here) | high (brand); Brazilian Gree units not checked one by one |
| Tosot (Gree brand) | **GREE**, **KELVINATOR** | T09H-SJ -> GREE ; T24H-ILF -> KELVINATOR | SmartIR 1200 ; https://github.com/Lucaslhm/Flipper-IRDB/blob/main/ACs/Tosot/Tosot_T24H-ILF.ir (decoded here) | high |
| Electrolux (Brazil) | **GREE** (preceded by an extra 56-bit frame with a 4.4 ms header) | QI/QE09-22 F/R (Ecoturbo), XI/XE09-22 F/R (Color Adapt): the GREE part decodes with the right temp/mode only when the first frame is skipped | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/1702.json (decoded here) | medium-high: protocol confirmed, but not known whether GREE alone (without the 1st frame) operates the unit |
| Electrolux (non-BR) | COOLIX, GREE, ELECTRA_AC, HAIER_AC_YRW02, TCL112AC | EACS/I-HAT/N3 -> COOLIX; EACS-HA -> GREE; EXP26U758CW / EACM-10 / EXP34U338HW -> ELECTRA_AC; ESV09CRO -> HAIER_AC_YRW02 | SmartIR 1700-1706, Flipper ACs/Electrolux ; ir_Electra.h, ir_Tcl.h `Brand: Electrolux` | medium (not Brazilian models) |
| Philco | **MIRAGE** (model KKG29AC1) | PAC9000ITQFM9W (Brazilian Philco split) | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/3000.json (decoded here; temps 16/17 track) | high |
| Komeco | **COOLIX** | unknown model | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/2620.json (decoded here) | high |
| Agratto | **TCL112AC** | ECST12FR4-02 / ECST19QFIR4-02 | https://github.com/smartHomeHub/SmartIR/blob/master/codes/climate/2980.json (decoded here, all 3 captures) ; a GitHub sketch assuming "Agratto = OEM Gree" exists but is unverified, contradicted by this capture | high (this model) |
| TCL / Semp TCL | **TCL112AC** | TAC-12CHSD/XA21I, TAC-12CHSD/XA71IN; ir_Tcl.h TAC-09CHSD | SmartIR 1900, 1901 (decoded here); no Semp TCL Brazilian model captured | medium |
| Hisense | **WHIRLPOOL_AC**, **KELON168** | DG11J1-99 / RCH-RZY1-0 -> WHIRLPOOL_AC ; DGR11R2 / AS-24HR4SQJUL -> KELON168 | SmartIR 1520-1524, Flipper ACs/Hisense, ACs/Kelon (decoded here) ; ir_Kelon.h | medium (non-BR models) |
| Fujitsu | **FUJITSU_AC** | AR-REB1E / AR-RY4 / AR-JW11 / AR-RAH2E etc. | ir_Fujitsu.h ; SmartIR 1280-1299, Flipper (decoded here) | high (brand), medium for Brazilian models |
| Daikin | **DAIKIN**, DAIKIN64/128/152/160/176/216 (model-dependent) | e.g. ATKC18TV2S -> DAIKIN152, FTXS -> DAIKIN/DAIKIN216 | ir_Daikin.h ; SmartIR 1100-1119, 5120-5127 (decoded here) | high (brand); variant per model unknown for BR |
| Hitachi | HITACHI_AC / AC1 / AC264 / AC296 (model-dependent) | RAK-50RPE -> HITACHI_AC; RAS-32CNH2 -> HITACHI_AC264; RAC-10EH1 -> HITACHI_AC296 | ir_Hitachi.h ; SmartIR 1080-1093 (several UNKNOWN) | medium |
| Trane | **GREE** | US Trane mini-split, remote YACIFBF; Trane Runtru decoded as GREE YAW1F in Tasmota | https://github.com/crankyoldgit/IRremoteESP8266/discussions/2041 , https://github.com/crankyoldgit/IRremoteESP8266/discussions/2235 | high (US models) / medium for Brazil |

## Brands with no usable evidence

- **No captures found, and no decoded reports:** EOS, Britânia, Rheem, Vix, Hq, Brastemp.
  - EOS: Frigelar/Flex brand, maker unknown.
  - Britânia: same group as the Philco brand in Brazil, so MIRAGE is a guess.
  - Rheem: Brazilian mini-splits, OEM unknown.
- **Partly covered:** one Consul remote type (SmartIR 1240) decodes as UNKNOWN, so it is not covered by any v2.9.0 protocol.

## Implications for the firmware list

- **COOLIX:** Springer (Maxiflex), Komeco, Elgin (HVQI12), Midea/Carrier (many).
- **GREE:** Gree, Tosot, Electrolux BR (QI/QE, XI/XE), Trane.
- **KELVINATOR:** Gree/Tosot YAPOF remotes.
- **WHIRLPOOL_AC:** Consul (CBV12CB), Hisense.
- **TCL112AC:** Agratto (ECST), TCL.
- **MIRAGE:** Philco.
- **ELECTRA_AC:** Elgin (HVQI18).
- **MIDEA:** newer Midea/Carrier remotes.
- **One protocol per brand:** LG / LG2 (LG), SAMSUNG_AC (Samsung), FUJITSU_AC (Fujitsu), DAIKIN* (Daikin), HITACHI_AC* (Hitachi), KELON168 (Hisense).
