/*
 * LOCAL ADDITION: video encoders and "quality" (VideoToolbox).
 *
 * An app tells a video encoder how good the picture must be either by a data rate or by
 * kVTCompressionPropertyKey_Quality, 0 to 1. Apple silicon's H.264 and HEVC encoders take both; an Intel Mac's take the
 * rate only and answer kVTPropertyNotSupportedErr, which an app made for Apple silicon does not expect (ffmpeg: "Error
 * setting bitrate property: -12900", no file). So when the encoder refuses the quality and takes a rate, the rate that
 * gives about that quality is set. An encoder that takes the quality (HEVC with alpha, the software one, JPEG) gets it
 * unchanged, one that takes neither (ProRes) refuses as before, and a rate the app has set itself stays.
 */
#include "../include/hao/runtime.h"
#include "../include/hao/bridge.h"
#include "../include/hao/dlsym_once.h"
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

typedef const void *cf;
enum { NOT_SUPPORTED = -12900, CF_DOUBLE = 13, CF_INT = 9 };

static cf cf_const(void *address) { return address ? *(const cf *)address : NULL; }
static bool number(cf n, double *v)
{
    unsigned long (*type)(cf) = (unsigned long (*)(cf))HAO_DLSYM("CFGetTypeID"), (*number_type)(void) = (unsigned long (*)(void))HAO_DLSYM("CFNumberGetTypeID");
    unsigned char (*get)(cf, long, void *) = (unsigned char (*)(cf, long, void *))HAO_DLSYM("CFNumberGetValue");
    return n && type && number_type && get && type(n) == number_type() && get(n, CF_DOUBLE, v);
}
static int copy_property(cf session, cf key, cf *out)
{
    int (*copy)(cf, cf, cf, void *) = (int (*)(cf, cf, cf, void *))HAO_DLSYM("VTSessionCopyProperty");
    *out = NULL;
    return copy && key ? copy(session, key, NULL, out) : NOT_SUPPORTED;
}
static void release(cf x)
{
    void (*r)(cf) = (void (*)(cf))HAO_DLSYM("CFRelease");
    if (x && r) r(x);
}
/* The last rates apps have set themselves. An encoder starts with a rate of its own (HEVC: 3.1 Mbit/s for 720p), so only
 * the pair says that the app chose it; a new session at an old one's address has another rate. */
static struct { cf session; double rate; } chosen[16];
static unsigned nchosen;
static pthread_mutex_t chosen_lock = PTHREAD_MUTEX_INITIALIZER;

static void choose_rate(cf session, double rate)
{
    pthread_mutex_lock(&chosen_lock);
    unsigned k = 0;
    while (k < 16 && chosen[k].session != session) k++;
    if (k == 16) k = nchosen++ % 16;
    chosen[k].session = session;
    chosen[k].rate = rate;
    pthread_mutex_unlock(&chosen_lock);
}
static bool chose_rate(cf session, double rate)
{
    bool yes = false;
    pthread_mutex_lock(&chosen_lock);
    for (unsigned k = 0; k < 16; k++) yes |= rate > 0 && chosen[k].session == session && chosen[k].rate == rate;
    pthread_mutex_unlock(&chosen_lock);
    return yes;
}

static double number_property(cf session, cf key)
{
    cf v;
    double d = 0;
    if (copy_property(session, key, &v) || !number(v, &d)) d = 0;
    release(v);
    return d;
}

/* Bits per second for QUALITY. 1080p at 30 pictures a second, HEVC: about 2.5 Mbit/s at 0.4, 4 at 0.5, 9 at 0.65, 55 at
 * 1; H.264 needs 1.6 times as much, and a small picture more for each of its pixels. */
int64_t hao_video_rate(double quality, double width, double height, double fps, bool h264)
{
    if (!(quality > 0)) quality = 0;
    if (quality > 1) quality = 1;
    if (!(fps >= 1 && fps <= 1000)) fps = 30;
    double pixels = width * height, rate = 0.04 * exp(5.15 * (quality - 0.4)) * pixels * fps * pow(pixels / (1920 * 1080), -0.25);
    if (h264) rate *= 1.6;
    return rate < 64000 ? 64000 : rate > 800e6 ? 800000000 : (int64_t)rate;
}

/* The rate for SESSION at QUALITY as a CFNumber, *kept: the app has set one itself; NULL: this is not such an encoder */
static cf rate_for(cf session, cf quality, bool *kept)
{
    cf (*in)(cf, cf) = (cf (*)(cf, cf))HAO_DLSYM("CFDictionaryGetValue");
    cf (*make)(cf, long, const void *) = (cf (*)(cf, long, const void *))HAO_DLSYM("CFNumberCreate");
    unsigned char (*starts)(cf, cf) = (unsigned char (*)(cf, cf))HAO_DLSYM("CFStringHasPrefix");
    cf (*string)(cf, const char *, uint32_t) = (cf (*)(cf, const char *, uint32_t))HAO_DLSYM("CFStringCreateWithCString");
    cf picture = NULL, id = NULL;
    double q, w = 0, h = 0;
    *kept = false;
    if (!in || !make || !starts || !string || !number(quality, &q)) return NULL;
    if (chose_rate(session, number_property(session, cf_const(HAO_DLSYM("kVTCompressionPropertyKey_AverageBitRate"))))) { *kept = true; return NULL; }
    if (copy_property(session, cf_const(HAO_DLSYM("kVTCompressionPropertyKey_VideoEncoderPixelBufferAttributes")), &picture) || !picture) return NULL;
    bool sized = number(in(picture, cf_const(HAO_DLSYM("kCVPixelBufferWidthKey"))), &w) &&
                 number(in(picture, cf_const(HAO_DLSYM("kCVPixelBufferHeightKey"))), &h) && w > 0 && h > 0;
    release(picture);
    if (!sized) return NULL;
    bool h264 = false;
    if (!copy_property(session, cf_const(HAO_DLSYM("kVTCompressionPropertyKey_EncoderID")), &id) && id) {
        cf p = string(NULL, "com.apple.videotoolbox.videoencoder.h264", 0x08000100 /* UTF-8 */);
        h264 = p && starts(id, p);
        release(p);
    }
    release(id);
    int64_t rate = hao_video_rate(q, w, h, number_property(session, cf_const(HAO_DLSYM("kVTCompressionPropertyKey_ExpectedFrameRate"))), h264);
    int as_int = (int)rate;
    HAO_LOG(1, "video encoder without a quality setting: %.0fx%.0f, quality %.2f -> %d bit/s\n", w, h, q, as_int);
    return make(NULL, CF_INT, &as_int);
}

static bool same_key(cf key, cf other)
{
    unsigned char (*equal)(cf, cf) = (unsigned char (*)(cf, cf))HAO_DLSYM("CFEqual");
    return key && other && equal && equal(key, other);
}

/* OSStatus VTSessionSetProperty(session, key, value) */
void hao_trap_vt_set(hao_thread *t, uint64_t arg)
{
    (void)arg;
    hao_cpu *c = &t->cpu;
    cf session = (cf)(uintptr_t)c->x[0], key = (cf)(uintptr_t)c->x[1], value = (cf)(uintptr_t)c->x[2];
    int (*set)(cf, cf, cf) = (int (*)(cf, cf, cf))HAO_DLSYM("VTSessionSetProperty");
    cf rate_key = cf_const(HAO_DLSYM("kVTCompressionPropertyKey_AverageBitRate"));
    int r = set ? set(session, key, value) : NOT_SUPPORTED;
    double own;
    if (r == NOT_SUPPORTED && same_key(key, cf_const(HAO_DLSYM("kVTCompressionPropertyKey_Quality")))) {
        bool kept;
        cf rate = rate_for(session, value, &kept);
        if (kept || (rate && set(session, rate_key, rate) == 0)) r = 0;
        release(rate);
    } else if (r == 0 && same_key(key, rate_key) && number(value, &own)) choose_rate(session, own);
    c->x[0] = (uint32_t)r;
}

/* OSStatus VTSessionSetProperties(session, dictionary): it answers 0 and leaves out a quality the encoder does not know */
void hao_trap_vt_set_all(hao_thread *t, uint64_t arg)
{
    (void)arg;
    hao_cpu *c = &t->cpu;
    cf session = (cf)(uintptr_t)c->x[0], all = (cf)(uintptr_t)c->x[1];
    int (*set)(cf, cf) = (int (*)(cf, cf))HAO_DLSYM("VTSessionSetProperties"), (*set_one)(cf, cf, cf) = (int (*)(cf, cf, cf))HAO_DLSYM("VTSessionSetProperty");
    cf (*in)(cf, cf) = (cf (*)(cf, cf))HAO_DLSYM("CFDictionaryGetValue");
    int r = set ? set(session, all) : NOT_SUPPORTED;
    cf q = cf_const(HAO_DLSYM("kVTCompressionPropertyKey_Quality")), b = cf_const(HAO_DLSYM("kVTCompressionPropertyKey_AverageBitRate"));
    if (r == 0 && all && q && b && in && set_one) {
        cf quality = in(all, q), rate = in(all, b);
        double own;
        if (rate && number(rate, &own)) choose_rate(session, own);
        else if (quality && set_one(session, q, quality) == NOT_SUPPORTED) {
            bool kept;
            cf made = rate_for(session, quality, &kept);
            if (made) set_one(session, b, made);
            release(made);
        }
    }
    c->x[0] = (uint32_t)r;
}
