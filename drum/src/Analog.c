/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdlib.h>
#include "Analog.h"
#include "../../core/fx.c"         /* its stages are static: taking the file in is how they are reached */

#define V_DRUM (3.1f * V_PER_UNIT) /* a full-level drum, in volts: the 303's loudest accent */

struct analog {
    fx_t f;
    fxp_t p;
    float sr;
    float dry[64]; unsigned dry_w;
    int mode;
};

analog_t *analog_new(float sr)
{
    analog_t *a = (analog_t *)malloc(sizeof *a);
    if (!a) return 0;
    a->sr = sr;
    analog_reset(a);
    return a;
}
void analog_free(analog_t *a) { free(a); }
void analog_reset(analog_t *a)
{
    fx_init(&a->f, a->sr);
    fx_defaults(&a->p);
    for (int i = 0; i < 64; i++) a->dry[i] = 0.f;
    a->dry_w = 0;
    a->mode = AN_DRY;
}
void analog_hall_detune(analog_t *a, float scale)
{
    for (int i = 0; i < 8; i++) a->f.rv_base[i] = a->f.rv_len[i] = (int)((float)a->f.rv_base[i] * scale);
    a->f.rv_gsize = -1;
}

void analog_drive(analog_t *a, int mode, float drive, float colour, const float *in, float *out, int n)
{
    fx_t *f = &a->f;
    fxp_t *p = &a->p;
    if (mode != a->mode) {                                       /* a new circuit starts from rest */
        a->mode = mode;
        for (int j = 0; j < 2 * FX_UPN; j++) f->up[j] = 0.f;
        for (int j = 0; j < 2 * FX_FIR; j++) f->dn[j] = 0.f;
        f->bx_vc = f->bx_v6 = 0.f; f->bx_J[0] = f->bx_J[1] = f->bx_J[2] = f->bx_J[3] = 0.f;
        f->hp_x = f->hp_y = f->vo = f->ih4 = f->ih5 = f->ih6 = f->v = f->ih7 = f->ih8 = f->dc_x = f->dc_y = 0.f;
    }
    if (mode == AN_DRY) {
        for (int i = 0; i < n; i++) {
            a->dry[a->dry_w & 63] = in[i];
            out[i] = a->dry[(a->dry_w - AN_LATENCY) & 63];
            a->dry_w++;
        }
        return;
    }
    p->pedal = mode == AN_RAT ? PEDAL_RAT : PEDAL_OFF;
    f->ks[FX_GAIN] = mode == AN_BX ? clampf(drive, 0.003f, 1.f) : 0.f;
    f->ks[FX_TILT] = mode == AN_BX ? colour : 0.5f;
    f->ks[FX_DRIVE] = drive;
    f->ks[FX_FILTER] = 0.85f * (1.f - colour);
    f->ks[FX_LEVEL] = 1.f;
    f->ks[FX_BLEND] = 1.f;
    coef_t c;
    coefs(f, p, &c);
    if (mode == AN_BX && f->ks[FX_TILT] != f->bx_t) bx_eq_build(f, f->ks[FX_TILT]);
    float pk_rat = 0.f, pk_bx = 0.f, y1 = 0.f;
    for (int i = 0; i < n; i++) {
        a->dry[a->dry_w & 63] = in[i];                           /* kept, so a change back to dry is in step */
        a->dry_w++;
        f->up_w = f->up_w ? f->up_w - 1 : FX_UPN - 1;
        f->up[f->up_w] = f->up[f->up_w + FX_UPN] = in[i] * V_DRUM;
        const float *x = f->up + f->up_w;
        for (int ph = 0; ph < FX_OS; ph++) {
            float u = 0.f;
            for (int j = ph, q = 0; j < FX_FIR; j += FX_OS, q++) u += f->h[j] * x[q];
            u *= (float)FX_OS;
            float y = mode == AN_RAT ? rat(f, &c, u, &pk_rat) * 1.5f : bx_eq(f, channel(f, &c, u, &pk_bx));
            y *= 1.f / V_DRUM;
            f->dn_w = f->dn_w ? f->dn_w - 1 : FX_FIR - 1;
            f->dn[f->dn_w] = f->dn[f->dn_w + FX_FIR] = y;
            if (ph == 0) {
                const float *d = f->dn + f->dn_w;
                y1 = 0.f;
                for (int j = 0; j < FX_FIR; j++) y1 += f->h[j] * d[j];
            }
        }
        out[i] = y1;
    }
    #define DZ(v) do { if ((v) < 1e-15f && (v) > -1e-15f) (v) = 0.f; } while (0)
    DZ(f->hp_x); DZ(f->hp_y); DZ(f->vo); DZ(f->ih4); DZ(f->ih5); DZ(f->ih6); DZ(f->v); DZ(f->ih7); DZ(f->ih8);
    DZ(f->dc_x); DZ(f->dc_y); DZ(f->bx_vc); DZ(f->bx_v6);
    for (int j = 0; j < 4; j++) DZ(f->bx_J[j]);
    #undef DZ
}

void analog_digital(analog_t *a, float bits, float rate, float djf, float djres, float *buf, int n)
{
    fx_t *f = &a->f;
    f->ks[FX_BITS] = bits; f->ks[FX_RATE] = rate; f->ks[FX_DJF] = djf; f->ks[FX_DJRES] = djres;
    a->p.sel[FXS_MOD] = MOD_OFF;
    if (bits <= 0.002f && rate <= 0.002f && djf > 0.496f && djf < 0.504f) { f->sv1 = f->sv2 = 0.f; return; }
    dcoef_t d;
    dcoefs(f, &a->p, &d);
    for (int i = 0; i < n; i++) buf[i] = digital(f, &d, buf[i]);
    if (f->sv1 < 1e-15f && f->sv1 > -1e-15f) f->sv1 = 0.f;
    if (f->sv2 < 1e-15f && f->sv2 > -1e-15f) f->sv2 = 0.f;
}

void analog_hall(analog_t *a, int size, float decay, float low, float high, float pre, float level,
                 const float *send, float *out, int n)
{
    fx_t *f = &a->f;
    fxp_t *p = &a->p;
    p->sel[FXS_RSIZE] = size;
    p->k[FX_RSEND] = 1.f;
    f->ks[FX_RDECAY] = decay; f->ks[FX_RLOW] = low; f->ks[FX_RHIGH] = high; f->ks[FX_RPRE] = pre; f->ks[FX_RLEVEL] = level;
    rcoef_t r = { 0 };
    /* rcoefs halves the lines' lengths for ROOM from rv_base, so the detune holds for both sizes */
    rcoefs(f, p, n, &r);
    if (!r.on || size == REV_OFF) return;
    float pk = 0.f;
    for (int i = 0; i < n; i++) out[i] += hall(f, &r, send[i], &pk) - send[i];
    for (int j = 0; j < 8; j++) if (f->rv_lp[j] < 1e-15f && f->rv_lp[j] > -1e-15f) f->rv_lp[j] = 0.f;
}
