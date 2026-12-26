// SPDX-License-Identifier: GPL-3.0-only
#include "Params.h"

namespace drum {

const char* const soundName[NSOUND] = { "Bass drum", "Snare", "Tom", "Clap", "Cowbell", "Closed hat", "Open hat", "Cymbal" };
const char* const soundShort[NSOUND] = { "BD", "SD", "TOM", "CP", "CB", "CH", "OH", "CY" };
const char* const bodyName[NSOUND][8] = {
    { "Tune", "Decay", "Punch",  "Sweep",   "Click",  "Sub",     "Shape",  "Tone" },
    { "Tune", "Decay", "Snappy", "Rattle",  "Punch",  "Ring",    "Shape",  "Tone" },
    { "Tune", "Decay", "Bend",   "Sweep",   "Click",  "Noise",   "Shape",  "Tone" },
    { "Tune", "Decay", "Spread", "Claps",   "Snap",   "Tail",    "Body",   "Tone" },
    { "Tune", "Decay", "Detune", "Balance", "Clank",  "Ring",    "Shape",  "Tone" },
    { "Tune", "Decay", "Metal",  "Noise",   "Sizzle", "Spread",  "Attack", "Tone" },
    { "Tune", "Decay", "Metal",  "Noise",   "Sizzle", "Spread",  "Attack", "Tone" },
    { "Tune", "Decay", "Metal",  "Noise",   "Sizzle", "Shimmer", "Attack", "Tone" },
};

const std::vector<ParamDef>& paramDefs()
{
    static const std::vector<ParamDef> defs = [] {
        struct Row { const char* id; const char* name; std::vector<std::string> choices; };
        const std::vector<std::string> off { "off", "on" };
        const Row per[NPS] = {
            {"b0","",{}}, {"b1","",{}}, {"b2","",{}}, {"b3","",{}}, {"b4","",{}}, {"b5","",{}}, {"b6","",{}}, {"b7","",{}},
            {"source","Source",{"synth","sample"}}, {"start","Sample start",{}}, {"reverse","Reverse",off},
            {"drvtype","Drive type",{"off","warm","BX mixer","RAT","fold"}}, {"drvamt","Drive",{}}, {"drvcol","Drive colour",{}},
            {"drvmix","Drive mix",{}}, {"drvtrim","Drive trim",{}},
            {"bits","Crush bits",{}}, {"rate","Crush rate",{}}, {"cpos","Crush after",{"drive","filter"}},
            {"cmix","Crush mix",{}}, {"cjit","Crush jitter",{}},
            {"ftype","Filter type",{"off","low-pass","high-pass","band-pass","notch"}}, {"cut","Cutoff",{}}, {"res","Resonance",{}},
            {"fenv","Filter env",{}}, {"fdec","Filter env time",{}}, {"fkey","Filter key",{}},
            {"eqlo","EQ bass",{}}, {"eqmid","EQ mid",{}}, {"eqfrq","EQ mid freq",{}}, {"eqhi","EQ treble",{}},
            {"lwave","LFO wave",{"triangle","sine","saw","square","random"}},
            {"ldest","LFO to",{"off","pitch","cutoff","level","pan","drive","width"}},
            {"lsync","LFO sync",{"free","1/16","1/8","1/4","1/2","1 bar"}},
            {"lspeed","LFO speed",{}}, {"ldepth","LFO depth",{}}, {"lretrig","LFO restart",off}, {"lphase","LFO phase",{}}, {"lfade","LFO fade",{}},
            {"level","Level",{}}, {"pan","Pan",{}}, {"width","Width",{}}, {"dsend","Delay send",{}}, {"rsend","Reverb send",{}},
            {"outbus","Output",{"main","own"}}, {"mute","Mute",off}, {"solo","Solo",off},
        };
        const Row master[NG] = {
            {"swing","Swing",{}}, {"mdrive","Master BX drive",{}}, {"mtilt","Master BX tilt",{}}, {"mbits","Master bits",{}},
            {"mrate","Master rate",{}}, {"djf","DJ filter",{}}, {"djres","DJ filter reso",{}},
            {"comp","Compress",{}}, {"att","Comp attack",{}}, {"rel","Comp release",{}}, {"pmix","Comp mix",{}},
            {"pump","Pump",{}}, {"pumpsrc","Pump from",{"off","kick","1/4","1/8","1/2"}},
            {"dtime","Delay time",{"off","1/16","1/8T","1/8","3/16","1/4","3/8","1/2"}}, {"dfb","Delay feedback",{}},
            {"dlow","Delay low cut",{}}, {"dhigh","Delay high cut",{}}, {"dwow","Delay wow",{}}, {"dlevel","Delay level",{}},
            {"rsize","Reverb size",{"off","room","hall"}}, {"rdecay","Reverb decay",{}}, {"rlow","Reverb low cut",{}},
            {"rhigh","Reverb high cut",{}}, {"rpre","Reverb pre-delay",{}}, {"rlevel","Reverb level",{}},
            {"out","Output level",{}}, {"pattern","Pattern",{}}, {"run","Pattern on",off},
            {"midi","MIDI plays",{"by note","by channel"}}, {"fill","Fill",off}, {"fxon","Effects on",off},
        };
        std::vector<float> d(NPARAM, 0.f);
        kitValues(0, d.data());
        d[(size_t)gp(G_PATTERN)] = 1.f; d[(size_t)gp(G_RUN)] = 1.f; d[(size_t)gp(G_MIDI)] = 0.f; d[(size_t)gp(G_FILL)] = 0.f; d[(size_t)gp(G_FXON)] = 1.f;
        std::vector<ParamDef> out;
        auto add = [&](const std::string& id, const std::string& name, const Row& r) {
            ParamDef p { id, name, 0.f, 1.f, d[out.size()], false, r.choices };
            if (! r.choices.empty()) { p.stepped = true; p.max = (float)r.choices.size() - 1.f; }
            out.push_back(p);
        };
        for (int s = 0; s < NSOUND; s++)
            for (int i = 0; i < NPS; i++) {
                const std::string name = std::string(soundShort[s]) + " " + (i < 8 ? bodyName[s][i] : per[i].name);
                add("s" + std::to_string(s + 1) + "_" + per[i].id, name, per[i]);
            }
        for (int g = 0; g < NG; g++) {
            add(master[g].id, master[g].name, master[g]);
            if (g == G_PATTERN) { out.back().min = 1.f; out.back().max = 16.f; out.back().stepped = true; }
        }
        return out;
    }();
    return defs;
}

const char* const kitName[NKIT] = { "Warehouse", "Long boom", "Hard punch", "Psy tight", "Dub room" };

bool kitSets(int i)
{
    if (i >= NSOUND * NPS) { const int g = i - NSOUND * NPS; return g != G_PATTERN && g != G_RUN && g != G_MIDI && g != G_FILL && g != G_FXON; }
    const int p = i % NPS;
    return p != P_OUTBUS && p != P_MUTE && p != P_SOLO;
}

void kitValues(int kit, float* v)
{
    static const float base[NPS] = {
        .5f, .5f, .5f, .5f, .5f, .5f, .5f, .5f,  0, 0, 0,  DRV_OFF, .3f, .5f, 1, .5f,  0, 0, 0, 1, 0,
        FLT_OFF, 1, .2f, .5f, .4f, 0,  .5f, .5f, .5f, .5f,  0, LD_OFF, 0, .35f, .3f, 1, 0, 0,
        .8f, .5f, 0, 0, 0, 0, 0, 0 };
    static const float body[NSOUND][8] = {
        { .38f, .55f, .60f, .35f, .30f, .30f, .25f, .55f },
        { .45f, .40f, .62f, .45f, .40f, .35f, .20f, .60f },
        { .40f, .50f, .40f, .45f, .20f, .10f, .15f, .50f },
        { .50f, .45f, .45f, .60f, .50f, .50f, .40f, .55f },
        { .50f, .35f, .50f, .50f, .40f, .50f, .30f, .50f },
        { .50f, .25f, .70f, .35f, .55f, .50f, .00f, .60f },
        { .50f, .50f, .70f, .35f, .55f, .50f, .00f, .55f },
        { .50f, .65f, .65f, .40f, .50f, .50f, .00f, .50f },
    };
    const float master[NG] = {
        0, 0, .5f, 0, 0, .5f, .3f,  .25f, .5f, .35f, 1, .30f, 1,
        4, .4f, .35f, .45f, .15f, .75f,  1, .35f, .45f, .4f, .15f, .75f,  .5f, 1, 1, 0, 0, 1 };
    for (int s = 0; s < NSOUND; s++) {
        float* p = v + s * NPS;
        for (int i = 0; i < NPS; i++) p[i] = base[i];
        for (int i = 0; i < 8; i++) p[i] = body[s][i];
    }
    for (int g = 0; g < NG; g++) v[gp(g)] = master[g];

    auto set = [&](int s, int p, float x) { v[sp(s, p)] = x; };
    auto g = [&](int i, float x) { v[gp(i)] = x; };
    // where the sounds sit: the same in every kit
    set(TOM, P_PAN, .36f); set(CB, P_PAN, .68f); set(CH, P_PAN, .56f); set(OH, P_PAN, .56f); set(CY, P_PAN, .40f);
    set(CP, P_WIDTH, .45f); set(CH, P_WIDTH, .55f); set(OH, P_WIDTH, .70f); set(CY, P_WIDTH, .80f);
    set(CP, P_LEVEL, .75f); set(CB, P_LEVEL, .55f); set(CH, P_LEVEL, .65f); set(OH, P_LEVEL, .60f); set(CY, P_LEVEL, .52f);
    set(SD, P_RSEND, .12f); set(TOM, P_RSEND, .10f); set(CP, P_RSEND, .20f); set(CY, P_RSEND, .15f);
    set(BD, P_DRVTYPE, DRV_WARM); set(BD, P_DRVAMT, .30f);

    if (kit == 1) {                      // Long boom: a deep, long bass drum, soft hats
        set(BD, P_B0, .22f); set(BD, P_B1, .82f); set(BD, P_B2, .42f); set(BD, P_B3, .45f); set(BD, P_B4, .12f); set(BD, P_B5, .65f);
        set(BD, P_B6, .05f); set(BD, P_B7, .40f); set(BD, P_DRVAMT, .18f);
        set(SD, P_B1, .55f); set(SD, P_B2, .7f); set(CH, P_B7, .5f); set(OH, P_B1, .6f);
        g(G_PUMPSRC, 0);
    } else if (kit == 2) {               // Hard punch: short, bright, the BX pushed
        set(BD, P_B0, .46f); set(BD, P_B1, .42f); set(BD, P_B2, .80f); set(BD, P_B3, .28f); set(BD, P_B4, .65f); set(BD, P_B5, .15f);
        set(BD, P_B6, .45f); set(BD, P_B7, .80f); set(BD, P_DRVTYPE, DRV_BX); set(BD, P_DRVAMT, .55f); set(BD, P_DRVCOL, .42f);
        set(SD, P_B4, .7f); set(SD, P_B7, .75f); set(SD, P_DRVTYPE, DRV_BX); set(SD, P_DRVAMT, .42f);
        set(CH, P_B7, .72f); set(OH, P_B7, .70f);
        g(G_COMP, .45f); g(G_PUMP, .2f); g(G_OUT, .46f);
    } else if (kit == 3) {               // Psy tight: a clicky short kick that leaves room for a bass line, sharp hats
        set(BD, P_B0, .44f); set(BD, P_B1, .36f); set(BD, P_B2, .88f); set(BD, P_B3, .24f); set(BD, P_B4, .55f); set(BD, P_B5, .20f);
        set(BD, P_B6, .15f); set(BD, P_B7, .72f); set(BD, P_DRVAMT, .42f);
        set(CH, P_B1, .18f); set(CH, P_B4, .75f); set(CH, P_B7, .78f); set(OH, P_B1, .38f); set(OH, P_B7, .72f);
        set(TOM, P_B2, .7f); set(TOM, P_DSEND, .25f); set(CP, P_DSEND, .2f);
        g(G_DTIME, 2); g(G_PUMP, .45f); g(G_RSIZE, 2); g(G_RDECAY, .42f); g(G_RLOW, .7f);
    } else if (kit == 4) {               // Dub room: dark, with the echo and the room up
        set(BD, P_B7, .35f); set(BD, P_B1, .65f);
        set(SD, P_DSEND, .45f); set(SD, P_RSEND, .25f); set(CP, P_DSEND, .3f); set(CB, P_DSEND, .5f); set(TOM, P_DSEND, .3f);
        for (int s = SD; s <= CY; s++) { set(s, P_FTYPE, FLT_LP); set(s, P_CUT, .82f); }
        g(G_DFB, .58f); g(G_DHIGH, .65f); g(G_DWOW, .35f); g(G_DLOW, .45f); g(G_RSIZE, 2); g(G_RDECAY, .5f);
    }
}

} // namespace drum
