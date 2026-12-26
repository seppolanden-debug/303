// SPDX-License-Identifier: GPL-3.0-only
// DRUM-1's knobs: NPS for each of the 8 sounds, then the master's. The order is saved in projects: add at the end.
#pragma once
#include <string>
#include <vector>

namespace drum {

constexpr int NSOUND = 8;
enum { BD, SD, TOM, CP, CB, CH, OH, CY };

enum {                                   // one sound's
    P_B0, P_B1, P_B2, P_B3, P_B4, P_B5, P_B6, P_B7,          // the body: what each means depends on the sound
    P_SOURCE, P_START, P_REVERSE,
    P_DRVTYPE, P_DRVAMT, P_DRVCOL, P_DRVMIX, P_DRVTRIM,
    P_BITS, P_RATE, P_CPOS, P_CMIX, P_CJIT,
    P_FTYPE, P_CUT, P_RES, P_FENV, P_FDEC, P_FKEY,
    P_EQLO, P_EQMID, P_EQFRQ, P_EQHI,
    P_LWAVE, P_LDEST, P_LSYNC, P_LSPEED, P_LDEPTH, P_LRETRIG, P_LPHASE, P_LFADE,
    P_LEVEL, P_PAN, P_WIDTH, P_DSEND, P_RSEND, P_OUTBUS, P_MUTE, P_SOLO,
    NPS
};
enum {                                   // the master's
    G_SWING, G_DRIVE, G_TILT, G_BITS, G_RATE, G_DJF, G_DJRES,
    G_COMP, G_ATT, G_REL, G_PMIX, G_PUMP, G_PUMPSRC,
    G_DTIME, G_DFB, G_DLOW, G_DHIGH, G_DWOW, G_DLEVEL,
    G_RSIZE, G_RDECAY, G_RLOW, G_RHIGH, G_RPRE, G_RLEVEL,
    G_OUT, G_PATTERN, G_RUN, G_MIDI, G_FILL, G_FXON,
    NG
};
constexpr int NPARAM = NSOUND * NPS + NG;
inline int sp(int sound, int p) { return sound * NPS + p; }
inline int gp(int g) { return NSOUND * NPS + g; }

enum { DRV_OFF, DRV_WARM, DRV_BX, DRV_RAT, DRV_FOLD, NDRV };
enum { FLT_OFF, FLT_LP, FLT_HP, FLT_BP, FLT_NOTCH, NFLT };
enum { LD_OFF, LD_PITCH, LD_CUTOFF, LD_LEVEL, LD_PAN, LD_DRIVE, LD_WIDTH, NLD };

struct ParamDef {
    std::string id, name;
    float min, max, def;
    bool stepped;
    std::vector<std::string> choices;
};
const std::vector<ParamDef>& paramDefs();

extern const char* const soundName[NSOUND];
extern const char* const soundShort[NSOUND];
extern const char* const bodyName[NSOUND][8];

constexpr int NKIT = 5;
extern const char* const kitName[NKIT];
void kitValues(int kit, float* v);       // v: NPARAM; everything a kit sets (not the pattern knobs)
bool kitSets(int param);                 // false for what choosing a kit leaves alone

} // namespace drum
