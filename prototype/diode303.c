/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * TB-303 style diode ladder filter, zero-delay feedback, solved per sample.
 *
 * Model: four coupled capacitor voltages y1..y4. Unlike the Moog ladder, the stages
 * are not buffered from each other: every capacitor feels the stage below AND above,
 * like a passive RC ladder, with each "resistor" replaced by a diode pair (tanh).
 * The bottom capacitor is 0.18 uF and the other three 0.33 uF, so stage 1 runs
 * a1 = 0.33/0.18 = 1.83 times faster.
 *
 *   u    = x - k*(y4 - z)                      resonance feedback, high-passed
 *   dy1  = w*a1*( tanh(u - y1)  - tanh(y1 - y2) )
 *   dy2  = w   *( tanh(y1 - y2) - tanh(y2 - y3) )
 *   dy3  = w   *( tanh(y2 - y3) - tanh(y3 - y4) )
 *   dy4  = w   *( tanh(y3 - y4) )
 *   dz   = wh  *( y4 - z )                     z = low-passed y4, so y4 - z is the HP
 *
 * Integrated with the trapezoidal rule (bilinear, prewarped), the implicit equation
 * for the new state is solved with Newton's method each sample, so the feedback loop
 * has no one-sample delay.
 */
#include <math.h>

#define NS 5

static void solve5(double J[NS][NS], double b[NS], double out[NS]) {
    /* Gaussian elimination with partial pivoting */
    double A[NS][NS + 1];
    for (int i = 0; i < NS; i++) {
        for (int j = 0; j < NS; j++) A[i][j] = J[i][j];
        A[i][NS] = b[i];
    }
    for (int c = 0; c < NS; c++) {
        int p = c; double m = fabs(A[c][c]);
        for (int r = c + 1; r < NS; r++) if (fabs(A[r][c]) > m) { m = fabs(A[r][c]); p = r; }
        if (p != c) for (int j = 0; j <= NS; j++) { double t = A[c][j]; A[c][j] = A[p][j]; A[p][j] = t; }
        for (int r = c + 1; r < NS; r++) {
            double f = A[r][c] / A[c][c];
            for (int j = c; j <= NS; j++) A[r][j] -= f * A[c][j];
        }
    }
    for (int i = NS - 1; i >= 0; i--) {
        double s = A[i][NS];
        for (int j = i + 1; j < NS; j++) s -= A[i][j] * out[j];
        out[i] = s / A[i][i];
    }
}

/* fhat = (T/2) * f(s, x), with g = tan(w T/2) and gh = tan(wh T/2) folded in */
static void fhat(const double s[NS], double x, double g, double gh, double k, double a1,
                 double f[NS], double J[NS][NS], int want_j) {
    double u = x - k * (s[3] - s[4]);
    double t0 = tanh(u - s[0]), t1 = tanh(s[0] - s[1]), t2 = tanh(s[1] - s[2]), t3 = tanh(s[2] - s[3]);
    f[0] = g * a1 * (t0 - t1);
    f[1] = g * (t1 - t2);
    f[2] = g * (t2 - t3);
    f[3] = g * t3;
    f[4] = gh * (s[3] - s[4]);
    if (!want_j) return;
    double d0 = 1 - t0 * t0, d1 = 1 - t1 * t1, d2 = 1 - t2 * t2, d3 = 1 - t3 * t3;
    for (int i = 0; i < NS; i++) for (int j = 0; j < NS; j++) J[i][j] = 0;
    J[0][0] = g * a1 * (-d0 - d1); J[0][1] = g * a1 * d1;
    J[0][3] = g * a1 * (-k * d0);  J[0][4] = g * a1 * (k * d0);
    J[1][0] = g * d1; J[1][1] = g * (-d1 - d2); J[1][2] = g * d2;
    J[2][1] = g * d2; J[2][2] = g * (-d2 - d3); J[2][3] = g * d3;
    J[3][2] = g * d3; J[3][3] = -g * d3;
    J[4][3] = gh; J[4][4] = -gh;
}

/*
 * x:  input, n samples
 * g:  per-sample tan(w*T/2) for the ladder cutoff
 * gh: tan(wh*T/2) for the feedback high-pass
 * k:  per-sample feedback amount
 * y:  output (y4), n samples
 * returns total Newton iterations used (for diagnostics)
 */
long diode303(const double *x, const double *g, double gh, const double *k, double a1,
              int n, double *y) {
    double s[NS] = {0, 0, 0, 0, 0}, fp[NS], J[NS][NS], f[NS], G[NS], d[NS], Jg[NS][NS];
    long iters = 0;
    fhat(s, x[0], g[0], gh, k[0], a1, fp, J, 0);
    for (int i = 0; i < n; i++) {
        double xi = x[i], gi = g[i], ki = k[i];
        double prev[NS];
        for (int j = 0; j < NS; j++) prev[j] = s[j];
        /* predictor: explicit step */
        for (int j = 0; j < NS; j++) s[j] = prev[j] + 2 * fp[j];
        for (int it = 0; it < 12; it++) {
            fhat(s, xi, gi, gh, ki, a1, f, J, 1);
            double err = 0;
            for (int j = 0; j < NS; j++) {
                G[j] = s[j] - prev[j] - fp[j] - f[j];
                for (int c = 0; c < NS; c++) Jg[j][c] = (j == c ? 1.0 : 0.0) - J[j][c];
            }
            solve5(Jg, G, d);
            for (int j = 0; j < NS; j++) { s[j] -= d[j]; err += fabs(d[j]); }
            iters++;
            if (err < 1e-10) break;
        }
        fhat(s, xi, gi, gh, ki, a1, fp, J, 0);
        y[i] = s[3];
    }
    return iters;
}
