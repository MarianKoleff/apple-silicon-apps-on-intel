/* An app made for Apple silicon asks video encoders for a quality; on an Intel Mac the translator turns it into a data
 * rate (runtime/src/videoquality.c). Encodes 2 s of a moving picture and prints the sizes and what the app was told. */
#include <VideoToolbox/VideoToolbox.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { W = 1280, H = 720, N = 60 };
static size_t bytes;
static int frames;
static void got(void *a, void *b, OSStatus r, VTEncodeInfoFlags f, CMSampleBufferRef s)
{
    if (r == 0 && s) { bytes += CMSampleBufferGetTotalSampleSize(s); frames++; }
}
static uint8_t picture[H][W + 5 * N];
static CFNumberRef num(double v) { return CFNumberCreate(NULL, kCFNumberDoubleType, &v); }

/* how: 0 quality, 1 quality in a dictionary, 2 a rate and then a quality; -1: the first refusal */
static long encode(CMVideoCodecType codec, int how, double quality)
{
    VTCompressionSessionRef c = NULL;
    bytes = 0; frames = 0;
    if (VTCompressionSessionCreate(NULL, W, H, codec, NULL, NULL, NULL, got, NULL, &c)) return -1;
    OSStatus r = 0;
    if (how == 1) {
        const void *k[] = {kVTCompressionPropertyKey_Quality, kVTCompressionPropertyKey_ExpectedFrameRate}, *v[] = {num(quality), num(30)};
        r = VTSessionSetProperties(c, CFDictionaryCreate(NULL, k, v, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    } else {
        if (how == 2) r = VTSessionSetProperty(c, kVTCompressionPropertyKey_AverageBitRate, num(700000));
        if (!r) r = VTSessionSetProperty(c, kVTCompressionPropertyKey_Quality, num(quality));
    }
    if (r) { VTCompressionSessionInvalidate(c); CFRelease(c); return r; }
    for (int n = 0; n < N; n++) {
        CVPixelBufferRef p = NULL;
        CVPixelBufferCreate(NULL, W, H, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, NULL, &p);
        CVPixelBufferLockBaseAddress(p, 0);
        for (int plane = 0; plane < 2; plane++) {
            uint8_t *b = CVPixelBufferGetBaseAddressOfPlane(p, plane);
            size_t row = CVPixelBufferGetBytesPerRowOfPlane(p, plane), h = CVPixelBufferGetHeightOfPlane(p, plane);
            for (size_t y = 0; y < h; y++) {
                if (plane) memset(b + y * row, 128, W);
                else memcpy(b + y * row, picture[y] + 5 * n, W);   /* it moves to the left */
            }
        }
        CVPixelBufferUnlockBaseAddress(p, 0);
        VTCompressionSessionEncodeFrame(c, p, CMTimeMake(n, 30), kCMTimeInvalid, NULL, NULL, NULL);
        CVPixelBufferRelease(p);
    }
    VTCompressionSessionCompleteFrames(c, kCMTimeInvalid);
    VTCompressionSessionInvalidate(c);
    CFRelease(c);
    return frames == N ? (long)bytes : -2;
}

int main(void)
{
    CMVideoCodecType codec[] = {kCMVideoCodecType_H264, kCMVideoCodecType_HEVC};
    int good = 0;
    unsigned noise = 1;
    for (int y = 0; y < H; y++) for (int x = 0; x < W + 5 * N; x++) {
        noise = noise * 1664525 + 1013904223;
        picture[y][x] = (uint8_t)(112 + 50 * sin(x / 9.0) * cos(y / 13.0) + (noise >> 27));
    }
    for (int k = 0; k < 2; k++) {
        long low = encode(codec[k], 0, 0.3), mid = encode(codec[k], 0, 0.5), high = encode(codec[k], 0, 0.75);
        long all = encode(codec[k], 1, 0.5), own = encode(codec[k], 2, 0.75);
        printf("%s low %ld middle %ld high %ld, as a set %ld, with a rate of its own %ld\n", k ? "HEVC" : "H.264", low, mid, high, all, own);
        good += low > 0 && mid > low * 1.3 && high > mid * 1.1 && all > mid * 0.7 && all < mid * 1.4 && own > 0 && own < mid;
    }
    long prores = encode(kCMVideoCodecType_AppleProRes422, 0, 0.5);
    printf("ProRes %ld\nvideo quality %s\n", prores, good == 2 && prores == kVTPropertyNotSupportedErr ? "ok" : "wrong");
    return 0;
}
