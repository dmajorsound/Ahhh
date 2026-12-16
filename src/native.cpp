// Native kernels: hot loops of the script written by hand in C++, called from the script as built-in functions.
//
// Rationale (2026-11-30, 1.5.1, faster): native tap loops. ahh_stand.md: 9.1.6 with Motion about 87 % -> 42 % of one
// core in the test (1.5.1 / 1.5.2).
// Why: the generated code reaches every array element through M() (an index check and a double -> int conversion per
// access). In the tap loop that is ~20 array accesses per tap and sample, 49 taps - most of the plug-in's time.
// Here the arrays are plain pointers. The arithmetic is the generated code's, operation for operation and in the
// same order (also the denormal flush of the script's "=" on memory, ASG), so the output is the same to the bit -
// checked with the null tests (stereo) and the 5.1 cases against the script version.
#include "gen.h"

namespace ahh {

// ahh_taps(wiD): the per-sample tap loop of @sample (jsfx/Ahh.jsfx, "TAPS" before the crossfade): every reflection
// tap reads the input delay at its time, through its wall / air filter and (first taps) the head shadow, onto the ears
// and - surround (pro_on) - onto its loudspeakers. Glides the taps' delays and gains while they move (tmov).
// Results in the globals ntDL / ntDR (direct), ntEL / ntER (reflections), ntSDL ... ntSER (the same for taps that are
// not crossfaded, tSt) and qLFm (the direct sound for the LFE); the loudspeaker sums go straight into qDR / qER / qSDR / qSER.
double Gen::ahh_taps(double wid) {
    double* m = mem.p;
    auto P = [&](double base) { return m + (int64_t)(base + 0.00001); };   // the script's array start (an alloc address)
    double* cdl = P(g_cdl);
    double* cdr = P(g_cdr);
    double* xdl = P(g_xdl);
    double* xdr = P(g_xdr);
    double* ddl = P(g_ddl);
    double* ddr = P(g_ddr);
    double* cgl = P(g_cgl);
    double* cgr = P(g_cgr);
    double* xgl = P(g_xgl);
    double* xgr = P(g_xgr);
    double* ca = P(g_ca);
    double* csm = P(g_csm);
    double* fda = P(g_fda);
    double* fdsm = P(g_fdsm);
    double* lpl = P(g_lpl);
    double* lpr = P(g_lpr);
    double* chl = P(g_chl);
    double* chr = P(g_chr);
    double* xhl = P(g_xhl);
    double* xhr = P(g_xhr);
    double* hdsl = P(g_hdsl);
    double* hdsr = P(g_hdsr);
    double* tst = P(g_tst);
    double* qlp = P(g_qlp);
    double* spli = P(g_spli);
    double* spln = P(g_spln);
    const bool tmov = B(g_tmov), mtrmp = B(g_mtrmp), fmov = B(g_fmov), pro = B(g_pro_on);
    const int qspk = (int)(g_qspk + 0.00001);
    double dirl = 0, dirr = 0, erl = 0, err = 0, sdl = 0, sdr = 0, sel = 0, ser = 0;
    int n = rt_i32(g_nt);
    if (n > 1048576) n = 1048576;
    for (int t = 0; t < n; t++) {
        const double ti = (double)t;
        if (tmov) {
            double gsm;
            if (mtrmp) {
                cdl[t] += ddl[t];
                cdr[t] += ddr[t];
                gsm = g_smm;
            } else {
                cdl[t] += (xdl[t] - cdl[t]) * g_smd;
                cdr[t] += (xdr[t] - cdr[t]) * g_smd;
                gsm = (xgl[t] + xgr[t]) > (cgl[t] + cgr[t]) ? g_smu : g_sm;
            }
            double gnx = cgl[t] + (xgl[t] - cgl[t]) * gsm;
            if (gnx > cgl[t] * g_grk + 1e-05) gnx = cgl[t] * g_grk + 1e-05;
            ASG(cgl[t], rt_min(gnx, rt_max(xgl[t], cgl[t])));
            gnx = cgr[t] + (xgr[t] - cgr[t]) * gsm;
            if (gnx > cgr[t] * g_grk + 1e-05) gnx = cgr[t] * g_grk + 1e-05;
            ASG(cgr[t], rt_min(gnx, rt_max(xgr[t], cgr[t])));
            if (pro) {   // the loudspeaker gains of this tap glide like the ear gains (only those in its list, see SPLI)
                double* qpp = P(g_qg5c + ti * qspk);
                double* qxx = P(g_qg5x + ti * qspk);
                double* qli = spli + t * qspk;
                int k = rt_i32(spln[t]);
                if (k > 1048576) k = 1048576;
                for (int i = 0; i < k; i++) {
                    const int j = (int)(qli[i] + 0.00001);
                    gnx = qpp[j] + (qxx[j] - qpp[j]) * gsm;
                    if (gnx > qpp[j] * g_grk + 1e-05) gnx = qpp[j] * g_grk + 1e-05;
                    ASG(qpp[j], rt_min(gnx, rt_max(qxx[j], qpp[j])));
                }
            }
        }
        if (fmov) {
            ca[t] += fda[t];
            csm[t] += fdsm[t];
        }
        if ((cgl[t] + cgr[t]) > 1e-07) {
            double vr = ti < g_itdn ? dlyreadhq(g_ibuf, g_maxin, wid, cdl[t]) : dlyread(g_ibuf, g_maxin, wid, cdl[t]);
            ASG(lpl[t], vr + (lpl[t] - vr) * ca[t]);
            double vl = lpl[t] + (vr - lpl[t]) * csm[t];
            if (ti < g_itdn) {
                const double vr0 = dlyreadhq(g_ibuf, g_maxin, wid, cdr[t]);
                ASG(lpr[t], vr0 + (lpr[t] - vr0) * ca[t]);
                vr = lpr[t] + (vr0 - lpr[t]) * csm[t];
                chl[t] += (xhl[t] - chl[t]) * g_sm;
                chr[t] += (xhr[t] - chr[t]) * g_sm;
                ASG(hdsl[t], vl + (hdsl[t] - vl) * chl[t]);
                vl = hdsl[t];
                ASG(hdsr[t], vr + (hdsr[t] - vr) * chr[t]);
                vr = hdsr[t];
            } else vr = vl;
            if (B(tst[t])) {
                if (t == 0) {
                    sdl += vl * cgl[t];
                    sdr += vr * cgr[t];
                } else {
                    sel += vl * cgl[t];
                    ser += vr * cgr[t];
                }
            } else {
                if (t == 0) {
                    dirl += vl * cgl[t];
                    dirr += vr * cgr[t];
                } else {
                    erl += vl * cgl[t];
                    err += vr * cgr[t];
                }
            }
            if (pro) {   // the tap once more without the ear cues, onto its loudspeakers
                double qvv = dlyread(g_ibuf, g_maxin, wid, (cdl[t] + cdr[t]) * 0.5);
                ASG(qlp[t], qvv + (qlp[t] - qvv) * ca[t]);
                qvv = qlp[t] + (qvv - qlp[t]) * csm[t];
                double* qpp = P(g_qg5c + ti * qspk);
                double* qaa = P(B(tst[t]) ? (t == 0 ? g_qsdr : g_qser) : (t == 0 ? g_qdr : g_qer));
                double* qli = spli + t * qspk;
                int k = rt_i32(spln[t]);
                if (k > 1048576) k = 1048576;
                for (int i = 0; i < k; i++) {
                    const int j = (int)(qli[i] + 0.00001);
                    qaa[j] += qvv * qpp[j];
                }
                if (t == 0) {
                    double qsq = 0.0;
                    for (int i = 0; i < k; i++) qsq += rt_sqr(qpp[(int)(qli[i] + 0.00001)]);
                    ASG(g_qlfm, qvv * rt_sqrt(qsq));
                }
            }
        }
    }
    g_ntdl = dirl;
    g_ntdr = dirr;
    g_ntel = erl;
    g_nter = err;
    g_ntsdl = sdl;
    g_ntsdr = sdr;
    g_ntsel = sel;
    g_ntser = ser;
    return 0.0;
}

// ahh_xtaps(wiD): during a scene crossfade the OLD tap set (frozen: oDL, oGL, oA ... qG5o) keeps playing - the same
// reads and filters as ahh_taps without gliding. Results in ntODL / ntODR (direct), ntOEL / ntOER (reflections);
// the loudspeaker sums go into qODR / qOER, qLFm is blended with the crossfade gains of the sample before (xgN / xgO).
double Gen::ahh_xtaps(double wid) {
    double* m = mem.p;
    auto P = [&](double base) { return m + (int64_t)(base + 0.00001); };
    double* odl = P(g_odl);
    double* odr = P(g_odr);
    double* ogl = P(g_ogl);
    double* ogr = P(g_ogr);
    double* oa = P(g_oa);
    double* osm = P(g_osm);
    double* olpl = P(g_olpl);
    double* olpr = P(g_olpr);
    double* ohl = P(g_ohl);
    double* ohr = P(g_ohr);
    double* ohdsl = P(g_ohdsl);
    double* ohdsr = P(g_ohdsr);
    double* qlpo = P(g_qlpo);
    double* splo = P(g_splo);
    double* splon = P(g_splon);
    const bool pro = B(g_pro_on);
    const int qspk = (int)(g_qspk + 0.00001);
    double xodl = 0, xodr = 0, xoel = 0, xoer = 0;
    int n = rt_i32(g_nt);
    if (n > 1048576) n = 1048576;
    for (int t = 0; t < n; t++) {
        const double ti = (double)t;
        if ((ogl[t] + ogr[t]) > 1e-07) {
            double vr = dlyread(g_ibuf, g_maxin, wid, odl[t]);
            ASG(olpl[t], vr + (olpl[t] - vr) * oa[t]);
            double vl = olpl[t] + (vr - olpl[t]) * osm[t];
            if (ti < g_itdn) {
                const double vr0 = dlyread(g_ibuf, g_maxin, wid, odr[t]);
                ASG(olpr[t], vr0 + (olpr[t] - vr0) * oa[t]);
                vr = olpr[t] + (vr0 - olpr[t]) * osm[t];
                ASG(ohdsl[t], vl + (ohdsl[t] - vl) * ohl[t]);
                vl = ohdsl[t];
                ASG(ohdsr[t], vr + (ohdsr[t] - vr) * ohr[t]);
                vr = ohdsr[t];
            } else vr = vl;
            if (t == 0) {
                xodl += vl * ogl[t];
                xodr += vr * ogr[t];
            } else {
                xoel += vl * ogl[t];
                xoer += vr * ogr[t];
            }
            if (pro) {
                double qvv = dlyread(g_ibuf, g_maxin, wid, (odl[t] + odr[t]) * 0.5);
                ASG(qlpo[t], qvv + (qlpo[t] - qvv) * oa[t]);
                qvv = qlpo[t] + (qvv - qlpo[t]) * osm[t];
                double* qpp = P(g_qg5o + ti * qspk);
                double* qaa = P(t == 0 ? g_qodr : g_qoer);
                double* qli = splo + t * qspk;
                int k = rt_i32(splon[t]);
                if (k > 1048576) k = 1048576;
                for (int i = 0; i < k; i++) {
                    const int j = (int)(qli[i] + 0.00001);
                    qaa[j] += qvv * qpp[j];
                }
                if (t == 0) {
                    double qsq = 0.0;
                    for (int i = 0; i < k; i++) qsq += rt_sqr(qpp[(int)(qli[i] + 0.00001)]);
                    ASG(g_qlfm, g_qlfm * g_xgn + qvv * rt_sqrt(qsq) * g_xgo);
                }
            }
        }
    }
    g_ntodl = xodl;
    g_ntodr = xodr;
    g_ntoel = xoel;
    g_ntoer = xoer;
    return 0.0;
}

}   // namespace ahh
