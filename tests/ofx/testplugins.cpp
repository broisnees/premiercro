// Two OpenFX plug-ins for the host's tests, built by the test itself:
//   test.a1edit.Mix   8-bit, filter context: blends towards the negative by
//                     "amount" (0..1), "channels" (choice: all, red only).
//   test.a1edit.Tint  float only, general context: multiplies by the RGB
//                     "color" and adds "lift" to red, with a defined but
//                     unconnected optional "Mask" clip.
#include <cmath>
#include <cstring>

#include "ofxImageEffect.h"
#include "ofxMemory.h"
#include "ofxMultiThread.h"
#include "ofxParam.h"
#include "ofxPixels.h"
#include "ofxProperty.h"

static OfxHost *gHost = nullptr;
static OfxImageEffectSuiteV1 *gEffect = nullptr;
static OfxPropertySuiteV1 *gProp = nullptr;
static OfxParameterSuiteV1 *gParam = nullptr;
static OfxMultiThreadSuiteV1 *gThread = nullptr;

static OfxStatus load()
{
    gEffect = (OfxImageEffectSuiteV1 *)gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1);
    gProp = (OfxPropertySuiteV1 *)gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1);
    gParam = (OfxParameterSuiteV1 *)gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1);
    gThread = (OfxMultiThreadSuiteV1 *)gHost->fetchSuite(gHost->host, kOfxMultiThreadSuite, 1);
    return gEffect && gProp && gParam && gThread ? kOfxStatOK : kOfxStatErrMissingHostFeature;
}

struct Images {
    OfxPropertySetHandle src = nullptr, dst = nullptr;
    char *srcData = nullptr, *dstData = nullptr;
    int srcRow = 0, dstRow = 0;
    OfxRectI srcBounds{}, dstBounds{};
};

static bool fetch(OfxImageEffectHandle effect, OfxTime time, Images &im)
{
    OfxImageClipHandle out, in;
    if (gEffect->clipGetHandle(effect, kOfxImageEffectOutputClipName, &out, nullptr) != kOfxStatOK
        || gEffect->clipGetHandle(effect, kOfxImageEffectSimpleSourceClipName, &in, nullptr) != kOfxStatOK)
        return false;
    if (gEffect->clipGetImage(out, time, nullptr, &im.dst) != kOfxStatOK || gEffect->clipGetImage(in, time, nullptr, &im.src) != kOfxStatOK)
        return false;
    void *p;
    gProp->propGetPointer(im.dst, kOfxImagePropData, 0, &p);
    im.dstData = (char *)p;
    gProp->propGetPointer(im.src, kOfxImagePropData, 0, &p);
    im.srcData = (char *)p;
    gProp->propGetInt(im.dst, kOfxImagePropRowBytes, 0, &im.dstRow);
    gProp->propGetInt(im.src, kOfxImagePropRowBytes, 0, &im.srcRow);
    gProp->propGetIntN(im.dst, kOfxImagePropBounds, 4, &im.dstBounds.x1);
    gProp->propGetIntN(im.src, kOfxImagePropBounds, 4, &im.srcBounds.x1);
    return true;
}

static void release(Images &im)
{
    if (im.src)
        gEffect->clipReleaseImage(im.src);
    if (im.dst)
        gEffect->clipReleaseImage(im.dst);
}

// ---- Mix ----

struct MixJob {
    Images *im;
    OfxRectI window;
    double amount;
    int channels;
};

static void mixRows(unsigned int index, unsigned int count, void *arg)
{
    MixJob *job = (MixJob *)arg;
    const int rows = job->window.y2 - job->window.y1;
    for (int y = job->window.y1 + rows * int(index) / int(count); y < job->window.y1 + rows * int(index + 1) / int(count); ++y) {
        OfxRGBAColourB *s = (OfxRGBAColourB *)(job->im->srcData + (y - job->im->srcBounds.y1) * job->im->srcRow);
        OfxRGBAColourB *d = (OfxRGBAColourB *)(job->im->dstData + (y - job->im->dstBounds.y1) * job->im->dstRow);
        for (int x = job->window.x1; x < job->window.x2; ++x) {
            const OfxRGBAColourB &a = s[x - job->im->srcBounds.x1];
            OfxRGBAColourB &b = d[x - job->im->dstBounds.x1];
            auto mix = [&](unsigned char v, bool on) {
                return (unsigned char)std::lround(on ? v + (a.a - v - v) * job->amount : v);
            };
            b.r = mix(a.r, true);
            b.g = mix(a.g, job->channels == 0);
            b.b = mix(a.b, job->channels == 0);
            b.a = a.a;
        }
    }
}

static OfxStatus mixMain(const char *action, const void *handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle)
{
    OfxImageEffectHandle effect = (OfxImageEffectHandle)handle;
    if (!strcmp(action, kOfxActionLoad))
        return load();
    if (!strcmp(action, kOfxActionDescribe)) {
        OfxPropertySetHandle p;
        gEffect->getPropertySet(effect, &p);
        gProp->propSetString(p, kOfxPropLabel, 0, "Test Mix");
        gProp->propSetString(p, kOfxImageEffectPluginPropGrouping, 0, "A1Edit Tests");
        gProp->propSetString(p, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextFilter);
        gProp->propSetString(p, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthByte);
        return kOfxStatOK;
    }
    if (!strcmp(action, kOfxImageEffectActionDescribeInContext)) {
        OfxPropertySetHandle p;
        gEffect->clipDefine(effect, kOfxImageEffectOutputClipName, &p);
        gProp->propSetString(p, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
        gEffect->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &p);
        gProp->propSetString(p, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
        OfxParamSetHandle params;
        gEffect->getParamSet(effect, &params);
        gParam->paramDefine(params, kOfxParamTypeDouble, "amount", &p);
        gProp->propSetString(p, kOfxPropLabel, 0, "Amount");
        gProp->propSetDouble(p, kOfxParamPropDefault, 0, 1.0);
        gProp->propSetDouble(p, kOfxParamPropMin, 0, 0.0);
        gProp->propSetDouble(p, kOfxParamPropMax, 0, 1.0);
        gParam->paramDefine(params, kOfxParamTypeChoice, "channels", &p);
        gProp->propSetString(p, kOfxPropLabel, 0, "Channels");
        gProp->propSetString(p, kOfxParamPropChoiceOption, 0, "All");
        gProp->propSetString(p, kOfxParamPropChoiceOption, 1, "Red Only");
        gProp->propSetInt(p, kOfxParamPropDefault, 0, 0);
        return kOfxStatOK;
    }
    if (!strcmp(action, kOfxImageEffectActionRender)) {
        OfxTime time;
        OfxRectI window;
        gProp->propGetDouble(inArgs, kOfxPropTime, 0, &time);
        gProp->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &window.x1);
        OfxParamSetHandle params;
        gEffect->getParamSet(effect, &params);
        OfxParamHandle amount, channels;
        gParam->paramGetHandle(params, "amount", &amount, nullptr);
        gParam->paramGetHandle(params, "channels", &channels, nullptr);
        MixJob job{nullptr, window, 1.0, 0};
        gParam->paramGetValueAtTime(amount, time, &job.amount);
        gParam->paramGetValueAtTime(channels, time, &job.channels);
        Images im;
        const bool ok = fetch(effect, time, im);
        job.im = &im;
        if (ok) {
            unsigned int cpus = 1;
            gThread->multiThreadNumCPUs(&cpus);
            gThread->multiThread(mixRows, cpus, &job);
        }
        release(im);
        return ok ? kOfxStatOK : kOfxStatFailed;
    }
    return kOfxStatReplyDefault;
}

// ---- Tint ----

static OfxStatus tintMain(const char *action, const void *handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle)
{
    OfxImageEffectHandle effect = (OfxImageEffectHandle)handle;
    if (!strcmp(action, kOfxActionLoad))
        return load();
    if (!strcmp(action, kOfxActionDescribe)) {
        OfxPropertySetHandle p;
        gEffect->getPropertySet(effect, &p);
        gProp->propSetString(p, kOfxPropLabel, 0, "Test Tint");
        gProp->propSetString(p, kOfxImageEffectPluginPropGrouping, 0, "A1Edit Tests");
        gProp->propSetString(p, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextGeneral);
        gProp->propSetString(p, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);
        return kOfxStatOK;
    }
    if (!strcmp(action, kOfxImageEffectActionDescribeInContext)) {
        OfxPropertySetHandle p;
        gEffect->clipDefine(effect, kOfxImageEffectOutputClipName, &p);
        gEffect->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &p);
        gEffect->clipDefine(effect, "Mask", &p);
        gProp->propSetInt(p, kOfxImageClipPropOptional, 0, 1);
        OfxParamSetHandle params;
        gEffect->getParamSet(effect, &params);
        gParam->paramDefine(params, kOfxParamTypeRGB, "color", &p);
        gProp->propSetDouble(p, kOfxParamPropDefault, 0, 1.0);
        gProp->propSetDouble(p, kOfxParamPropDefault, 1, 1.0);
        gProp->propSetDouble(p, kOfxParamPropDefault, 2, 1.0);
        gParam->paramDefine(params, kOfxParamTypeDouble, "lift", &p);
        gProp->propSetDouble(p, kOfxParamPropDefault, 0, 0.0);
        return kOfxStatOK;
    }
    if (!strcmp(action, kOfxActionCreateInstance)) {
        // Instance data round trip.
        OfxPropertySetHandle p;
        gEffect->getPropertySet(effect, &p);
        static int marker = 42;
        gProp->propSetPointer(p, kOfxPropInstanceData, 0, &marker);
        return kOfxStatOK;
    }
    if (!strcmp(action, kOfxImageEffectActionRender)) {
        OfxPropertySetHandle p;
        gEffect->getPropertySet(effect, &p);
        void *data = nullptr;
        gProp->propGetPointer(p, kOfxPropInstanceData, 0, &data);
        if (!data || *(int *)data != 42)
            return kOfxStatFailed;
        OfxImageClipHandle mask;
        OfxPropertySetHandle maskImage;
        if (gEffect->clipGetHandle(effect, "Mask", &mask, nullptr) == kOfxStatOK && gEffect->clipGetImage(mask, 0, nullptr, &maskImage) == kOfxStatOK)
            return kOfxStatFailed; // unconnected: no image
        OfxTime time;
        OfxRectI window;
        gProp->propGetDouble(inArgs, kOfxPropTime, 0, &time);
        gProp->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &window.x1);
        OfxParamSetHandle params;
        gEffect->getParamSet(effect, &params);
        OfxParamHandle color, lift;
        gParam->paramGetHandle(params, "color", &color, nullptr);
        gParam->paramGetHandle(params, "lift", &lift, nullptr);
        double r, g, b, l;
        gParam->paramGetValueAtTime(color, time, &r, &g, &b);
        gParam->paramGetValueAtTime(lift, time, &l);
        Images im;
        const bool ok = fetch(effect, time, im);
        if (ok)
            for (int y = window.y1; y < window.y2; ++y) {
                OfxRGBAColourF *s = (OfxRGBAColourF *)(im.srcData + (y - im.srcBounds.y1) * im.srcRow);
                OfxRGBAColourF *d = (OfxRGBAColourF *)(im.dstData + (y - im.dstBounds.y1) * im.dstRow);
                for (int x = window.x1; x < window.x2; ++x) {
                    d[x].r = float(s[x].r * r + l * s[x].a);
                    d[x].g = float(s[x].g * g);
                    d[x].b = float(s[x].b * b);
                    d[x].a = s[x].a;
                }
            }
        release(im);
        return ok ? kOfxStatOK : kOfxStatFailed;
    }
    return kOfxStatReplyDefault;
}

static void setHost(OfxHost *host) { gHost = host; }

static OfxPlugin mix = {kOfxImageEffectPluginApi, 1, "test.a1edit.Mix", 1, 0, setHost, mixMain};
static OfxPlugin tint = {kOfxImageEffectPluginApi, 1, "test.a1edit.Tint", 1, 0, setHost, tintMain};

extern "C" {
OfxExport int OfxGetNumberOfPlugins(void) { return 2; }
OfxExport OfxPlugin *OfxGetPlugin(int nth) { return nth == 0 ? &mix : nth == 1 ? &tint : nullptr; }
}
