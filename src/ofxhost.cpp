#include "ofxhost.h"

#include "effects.h"

#include "ofx/ofxCore.h"
#include "ofx/ofxImageEffect.h"
#include "ofx/ofxMemory.h"
#include "ofx/ofxMessage.h"
#include "ofx/ofxMultiThread.h"
#include "ofx/ofxParam.h"
#include "ofx/ofxProperty.h"

#include <QColor>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QMutex>
#include <QSet>
#include <QThread>

#include <cstdarg>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ofx {

namespace {

// ---- Properties ------------------------------------------------------------------

struct Property {
    char type = 's'; // i, d, s, p
    std::vector<int> ints;
    std::vector<double> doubles;
    std::vector<std::string> strings;
    std::vector<void *> pointers;
    int size() const
    {
        return type == 'i' ? int(ints.size()) : type == 'd' ? int(doubles.size()) : type == 's' ? int(strings.size()) : int(pointers.size());
    }
};

struct PropSet {
    std::map<std::string, Property> props;
    Property &at(const char *name, char type)
    {
        Property &p = props[name];
        if (p.size() == 0)
            p.type = type;
        return p;
    }
    const Property *find(const char *name) const
    {
        auto it = props.find(name);
        return it == props.end() ? nullptr : &it->second;
    }
    void setInt(const char *name, std::initializer_list<int> v) { Property &p = at(name, 'i'); p.type = 'i'; p.ints = v; }
    void setDouble(const char *name, std::initializer_list<double> v) { Property &p = at(name, 'd'); p.type = 'd'; p.doubles = v; }
    void setString(const char *name, std::initializer_list<std::string> v) { Property &p = at(name, 's'); p.type = 's'; p.strings = v; }
    void setPointer(const char *name, void *v) { Property &p = at(name, 'p'); p.type = 'p'; p.pointers = {v}; }
    std::string string(const char *name, int index = 0) const
    {
        const Property *p = find(name);
        return p && p->type == 's' && index < int(p->strings.size()) ? p->strings[size_t(index)] : std::string();
    }
    double number(const char *name, int index, double otherwise) const
    {
        const Property *p = find(name);
        if (!p)
            return otherwise;
        if (p->type == 'd' && index < int(p->doubles.size()))
            return p->doubles[size_t(index)];
        if (p->type == 'i' && index < int(p->ints.size()))
            return p->ints[size_t(index)];
        return otherwise;
    }
};

PropSet *props(OfxPropertySetHandle h) { return reinterpret_cast<PropSet *>(h); }
OfxPropertySetHandle handle(PropSet *p) { return reinterpret_cast<OfxPropertySetHandle>(p); }

template <typename T> std::vector<T> &values(Property &p);
template <> std::vector<int> &values(Property &p) { return p.ints; }
template <> std::vector<double> &values(Property &p) { return p.doubles; }
template <> std::vector<std::string> &values(Property &p) { return p.strings; }
template <> std::vector<void *> &values(Property &p) { return p.pointers; }
template <typename T> constexpr char typeOf();
template <> constexpr char typeOf<int>() { return 'i'; }
template <> constexpr char typeOf<double>() { return 'd'; }
template <> constexpr char typeOf<std::string>() { return 's'; }
template <> constexpr char typeOf<void *>() { return 'p'; }

template <typename T> OfxStatus setValue(OfxPropertySetHandle h, const char *name, int index, const T &value)
{
    if (!h || !name || index < 0)
        return kOfxStatErrBadHandle;
    Property &p = props(h)->props[name];
    if (p.type != typeOf<T>()) {
        // Setting an int property with a double (or the reverse) converts.
        if (typeOf<T>() == 'd' && p.type == 'i' && p.size() > 0) {
            if (index >= int(p.ints.size()))
                p.ints.resize(size_t(index) + 1);
            if constexpr (std::is_same_v<T, double>)
                p.ints[size_t(index)] = int(value);
            return kOfxStatOK;
        }
        p = Property();
        p.type = typeOf<T>();
    }
    std::vector<T> &v = values<T>(p);
    if (index >= int(v.size()))
        v.resize(size_t(index) + 1);
    v[size_t(index)] = value;
    return kOfxStatOK;
}

template <typename T> OfxStatus getValue(OfxPropertySetHandle h, const char *name, int index, T *out)
{
    if (!h || !name || !out)
        return kOfxStatErrBadHandle;
    auto it = props(h)->props.find(name);
    if (it == props(h)->props.end())
        return kOfxStatErrUnknown;
    Property &p = it->second;
    if constexpr (std::is_same_v<T, double>) {
        if (p.type == 'i') {
            if (index < 0 || index >= int(p.ints.size()))
                return kOfxStatErrBadIndex;
            *out = p.ints[size_t(index)];
            return kOfxStatOK;
        }
    }
    if constexpr (std::is_same_v<T, int>) {
        if (p.type == 'd') {
            if (index < 0 || index >= int(p.doubles.size()))
                return kOfxStatErrBadIndex;
            *out = int(p.doubles[size_t(index)]);
            return kOfxStatOK;
        }
    }
    if (p.type != typeOf<T>())
        return kOfxStatErrValue;
    std::vector<T> &v = values<T>(p);
    if (index < 0 || index >= int(v.size()))
        return kOfxStatErrBadIndex;
    *out = v[size_t(index)];
    return kOfxStatOK;
}

OfxStatus propSetPointer(OfxPropertySetHandle h, const char *n, int i, void *v) { return setValue<void *>(h, n, i, v); }
OfxStatus propSetString(OfxPropertySetHandle h, const char *n, int i, const char *v) { return setValue<std::string>(h, n, i, v ? v : ""); }
OfxStatus propSetDouble(OfxPropertySetHandle h, const char *n, int i, double v) { return setValue<double>(h, n, i, v); }
OfxStatus propSetInt(OfxPropertySetHandle h, const char *n, int i, int v)
{
    // An int given to a double property is a double.
    if (h && n) {
        auto it = props(h)->props.find(n);
        if (it != props(h)->props.end() && it->second.type == 'd')
            return setValue<double>(h, n, i, v);
    }
    return setValue<int>(h, n, i, v);
}
OfxStatus propSetPointerN(OfxPropertySetHandle h, const char *n, int c, void *const *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propSetPointer(h, n, i, v[i]); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propSetStringN(OfxPropertySetHandle h, const char *n, int c, const char *const *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propSetString(h, n, i, v[i]); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propSetDoubleN(OfxPropertySetHandle h, const char *n, int c, const double *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propSetDouble(h, n, i, v[i]); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propSetIntN(OfxPropertySetHandle h, const char *n, int c, const int *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propSetInt(h, n, i, v[i]); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propGetPointer(OfxPropertySetHandle h, const char *n, int i, void **v) { return getValue<void *>(h, n, i, v); }
OfxStatus propGetString(OfxPropertySetHandle h, const char *n, int i, char **v)
{
    if (!h || !n || !v)
        return kOfxStatErrBadHandle;
    auto it = props(h)->props.find(n);
    if (it == props(h)->props.end())
        return kOfxStatErrUnknown;
    if (it->second.type != 's')
        return kOfxStatErrValue;
    if (i < 0 || i >= int(it->second.strings.size()))
        return kOfxStatErrBadIndex;
    *v = const_cast<char *>(it->second.strings[size_t(i)].c_str());
    return kOfxStatOK;
}
OfxStatus propGetDouble(OfxPropertySetHandle h, const char *n, int i, double *v) { return getValue<double>(h, n, i, v); }
OfxStatus propGetInt(OfxPropertySetHandle h, const char *n, int i, int *v) { return getValue<int>(h, n, i, v); }
OfxStatus propGetPointerN(OfxPropertySetHandle h, const char *n, int c, void **v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propGetPointer(h, n, i, v + i); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propGetStringN(OfxPropertySetHandle h, const char *n, int c, char **v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propGetString(h, n, i, v + i); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propGetDoubleN(OfxPropertySetHandle h, const char *n, int c, double *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propGetDouble(h, n, i, v + i); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propGetIntN(OfxPropertySetHandle h, const char *n, int c, int *v)
{
    for (int i = 0; i < c; ++i)
        if (const OfxStatus s = propGetInt(h, n, i, v + i); s != kOfxStatOK)
            return s;
    return kOfxStatOK;
}
OfxStatus propReset(OfxPropertySetHandle h, const char *n)
{
    if (!h || !n)
        return kOfxStatErrBadHandle;
    return props(h)->props.count(n) ? kOfxStatOK : kOfxStatErrUnknown;
}
OfxStatus propGetDimension(OfxPropertySetHandle h, const char *n, int *count)
{
    if (!h || !n || !count)
        return kOfxStatErrBadHandle;
    auto it = props(h)->props.find(n);
    if (it == props(h)->props.end())
        return kOfxStatErrUnknown;
    *count = it->second.size();
    return kOfxStatOK;
}

OfxPropertySuiteV1 propertySuite()
{
    OfxPropertySuiteV1 s;
    s.propSetPointer = propSetPointer;
    s.propSetString = propSetString;
    s.propSetDouble = propSetDouble;
    s.propSetInt = propSetInt;
    s.propSetPointerN = propSetPointerN;
    s.propSetStringN = propSetStringN;
    s.propSetDoubleN = propSetDoubleN;
    s.propSetIntN = propSetIntN;
    s.propGetPointer = propGetPointer;
    s.propGetString = propGetString;
    s.propGetDouble = propGetDouble;
    s.propGetInt = propGetInt;
    s.propGetPointerN = propGetPointerN;
    s.propGetStringN = propGetStringN;
    s.propGetDoubleN = propGetDoubleN;
    s.propGetIntN = propGetIntN;
    s.propReset = propReset;
    s.propGetDimension = propGetDimension;
    return s;
}

// ---- Effects, clips, params, images -----------------------------------------------

struct Instance;

struct Param {
    std::string type, name;
    PropSet props;
};

struct ParamSet {
    PropSet props;
    std::vector<std::unique_ptr<Param>> params;
    Instance *owner = nullptr;
    Param *find(const char *name)
    {
        for (auto &p : params)
            if (p->name == name)
                return p.get();
        return nullptr;
    }
};

struct ClipHandle {
    std::string name;
    PropSet props;
    Instance *owner = nullptr;
};

struct Picture {
    PropSet props;
};

struct Entry;

// A descriptor (describe actions) or an instance: the same shape.
struct Instance {
    PropSet props;
    ParamSet params;
    std::vector<std::unique_ptr<ClipHandle>> clips;
    Entry *entry = nullptr;
    // While rendering: the effect whose values the params read, the
    // picture going in and the one coming out.
    const ::Effect *current = nullptr;
    double fps = 30;
    void *source = nullptr, *output = nullptr;
    int width = 0, height = 0, rowBytes = 0;
    bool floats = false;
    ClipHandle *clip(const char *name)
    {
        for (auto &c : clips)
            if (c->name == name)
                return c.get();
        return nullptr;
    }
};

Instance *instanceOf(OfxImageEffectHandle h) { return reinterpret_cast<Instance *>(h); }

struct Entry {
    QString file;
    OfxPlugin *plugin = nullptr;
    Plugin info;
    Instance descriptor;      // from describe
    Instance contextual;      // from describe in context
    std::unique_ptr<Instance> instance;
    bool created = false;
    std::mutex lock;
};

std::vector<std::unique_ptr<Entry>> &entries()
{
    static std::vector<std::unique_ptr<Entry>> list;
    return list;
}
QMutex g_scanLock;

Entry *entryFor(const QString &type)
{
    if (!type.startsWith("ofx:"))
        return nullptr;
    const QString id = type.mid(4);
    QMutexLocker locker(&g_scanLock);
    for (auto &e : entries())
        if (e->info.identifier == id)
            return e.get();
    return nullptr;
}

OfxStatus getPropertySet(OfxImageEffectHandle h, OfxPropertySetHandle *out)
{
    if (!h || !out)
        return kOfxStatErrBadHandle;
    *out = handle(&instanceOf(h)->props);
    return kOfxStatOK;
}
OfxStatus getParamSet(OfxImageEffectHandle h, OfxParamSetHandle *out)
{
    if (!h || !out)
        return kOfxStatErrBadHandle;
    *out = reinterpret_cast<OfxParamSetHandle>(&instanceOf(h)->params);
    return kOfxStatOK;
}
OfxStatus clipDefine(OfxImageEffectHandle h, const char *name, OfxPropertySetHandle *out)
{
    if (!h || !name)
        return kOfxStatErrBadHandle;
    Instance *in = instanceOf(h);
    ClipHandle *c = in->clip(name);
    if (!c) {
        in->clips.push_back(std::make_unique<ClipHandle>());
        c = in->clips.back().get();
        c->name = name;
        c->owner = in;
        c->props.setString(kOfxPropType, {kOfxTypeClip});
        c->props.setString(kOfxPropName, {name});
        c->props.setInt(kOfxImageClipPropOptional, {0});
    }
    if (out)
        *out = handle(&c->props);
    return kOfxStatOK;
}
OfxStatus clipGetHandle(OfxImageEffectHandle h, const char *name, OfxImageClipHandle *clip, OfxPropertySetHandle *out)
{
    if (!h || !name || !clip)
        return kOfxStatErrBadHandle;
    ClipHandle *c = instanceOf(h)->clip(name);
    if (!c)
        return kOfxStatErrUnknown;
    *clip = reinterpret_cast<OfxImageClipHandle>(c);
    if (out)
        *out = handle(&c->props);
    return kOfxStatOK;
}
OfxStatus clipGetPropertySet(OfxImageClipHandle clip, OfxPropertySetHandle *out)
{
    if (!clip || !out)
        return kOfxStatErrBadHandle;
    *out = handle(&reinterpret_cast<ClipHandle *>(clip)->props);
    return kOfxStatOK;
}
OfxStatus clipGetImage(OfxImageClipHandle clip, OfxTime, const OfxRectD *, OfxPropertySetHandle *out)
{
    if (!clip || !out)
        return kOfxStatErrBadHandle;
    ClipHandle *c = reinterpret_cast<ClipHandle *>(clip);
    Instance *in = c->owner;
    const bool output = c->name == kOfxImageEffectOutputClipName;
    const bool source = c->name == kOfxImageEffectSimpleSourceClipName;
    void *data = output ? in->output : source ? in->source : nullptr;
    if (!data)
        return kOfxStatFailed; // an unconnected clip (a mask, say)
    auto *picture = new Picture;
    PropSet &p = picture->props;
    p.setString(kOfxPropType, {kOfxTypeImage});
    p.setString(kOfxImageEffectPropPixelDepth, {in->floats ? kOfxBitDepthFloat : kOfxBitDepthByte});
    p.setString(kOfxImageEffectPropComponents, {kOfxImageComponentRGBA});
    p.setString(kOfxImageEffectPropPreMultiplication, {kOfxImagePreMultiplied});
    p.setDouble(kOfxImageEffectPropRenderScale, {1.0, 1.0});
    p.setDouble(kOfxImagePropPixelAspectRatio, {1.0});
    // OpenFX counts rows from the bottom; ours run top down, so the data
    // starts at the last row and steps back.
    char *bottom = static_cast<char *>(data) + qint64(in->height - 1) * in->rowBytes;
    p.setPointer(kOfxImagePropData, bottom);
    p.setInt(kOfxImagePropBounds, {0, 0, in->width, in->height});
    p.setInt(kOfxImagePropRegionOfDefinition, {0, 0, in->width, in->height});
    p.setInt(kOfxImagePropRowBytes, {-in->rowBytes});
    p.setString(kOfxImagePropField, {kOfxImageFieldNone});
    p.setString(kOfxImagePropUniqueIdentifier, {output ? "output" : "source"});
    *out = handle(&picture->props);
    return kOfxStatOK;
}
OfxStatus clipReleaseImage(OfxPropertySetHandle h)
{
    if (!h)
        return kOfxStatErrBadHandle;
    delete reinterpret_cast<Picture *>(h); // props is the first member
    return kOfxStatOK;
}
OfxStatus clipGetRegionOfDefinition(OfxImageClipHandle clip, OfxTime, OfxRectD *bounds)
{
    if (!clip || !bounds)
        return kOfxStatErrBadHandle;
    const Instance *in = reinterpret_cast<ClipHandle *>(clip)->owner;
    *bounds = {0, 0, double(in->width), double(in->height)};
    return kOfxStatOK;
}
int abortRender(OfxImageEffectHandle) { return 0; }

struct Memory {
    std::vector<char> bytes;
    int locks = 0;
};
OfxStatus imageMemoryAlloc(OfxImageEffectHandle, size_t n, OfxImageMemoryHandle *out)
{
    if (!out)
        return kOfxStatErrBadHandle;
    auto *m = new (std::nothrow) Memory;
    if (!m)
        return kOfxStatErrMemory;
    try {
        m->bytes.resize(n);
    } catch (...) {
        delete m;
        return kOfxStatErrMemory;
    }
    *out = reinterpret_cast<OfxImageMemoryHandle>(m);
    return kOfxStatOK;
}
OfxStatus imageMemoryFree(OfxImageMemoryHandle h)
{
    delete reinterpret_cast<Memory *>(h);
    return kOfxStatOK;
}
OfxStatus imageMemoryLock(OfxImageMemoryHandle h, void **out)
{
    if (!h || !out)
        return kOfxStatErrBadHandle;
    Memory *m = reinterpret_cast<Memory *>(h);
    ++m->locks;
    *out = m->bytes.data();
    return kOfxStatOK;
}
OfxStatus imageMemoryUnlock(OfxImageMemoryHandle h)
{
    if (!h)
        return kOfxStatErrBadHandle;
    --reinterpret_cast<Memory *>(h)->locks;
    return kOfxStatOK;
}

OfxImageEffectSuiteV1 imageEffectSuite()
{
    OfxImageEffectSuiteV1 s;
    s.getPropertySet = getPropertySet;
    s.getParamSet = getParamSet;
    s.clipDefine = clipDefine;
    s.clipGetHandle = clipGetHandle;
    s.clipGetPropertySet = clipGetPropertySet;
    s.clipGetImage = clipGetImage;
    s.clipReleaseImage = clipReleaseImage;
    s.clipGetRegionOfDefinition = clipGetRegionOfDefinition;
    s.abort = abortRender;
    s.imageMemoryAlloc = imageMemoryAlloc;
    s.imageMemoryFree = imageMemoryFree;
    s.imageMemoryLock = imageMemoryLock;
    s.imageMemoryUnlock = imageMemoryUnlock;
    return s;
}

// ---- Parameters -------------------------------------------------------------------

ParamSet *paramSetOf(OfxParamSetHandle h) { return reinterpret_cast<ParamSet *>(h); }
Param *paramOf(OfxParamHandle h) { return reinterpret_cast<Param *>(h); }

// The effect key(s) a parameter's values live under.
QString keyOf(const Param &p, int dimension = -1)
{
    const QString base = QString::fromStdString(p.name);
    if (dimension < 0)
        return base;
    static const char *xy[] = {"_x", "_y", "_z"};
    return base + xy[std::min(dimension, 2)];
}

int dimensionsOf(const std::string &type)
{
    if (type == kOfxParamTypeDouble2D || type == kOfxParamTypeInteger2D)
        return 2;
    if (type == kOfxParamTypeDouble3D || type == kOfxParamTypeInteger3D)
        return 3;
    return 1;
}

OfxStatus paramDefine(OfxParamSetHandle set, const char *type, const char *name, OfxPropertySetHandle *out)
{
    if (!set || !type || !name)
        return kOfxStatErrBadHandle;
    ParamSet *ps = paramSetOf(set);
    if (ps->find(name))
        return kOfxStatErrExists;
    ps->params.push_back(std::make_unique<Param>());
    Param *p = ps->params.back().get();
    p->type = type;
    p->name = name;
    p->props.setString(kOfxPropType, {kOfxTypeParameter});
    p->props.setString(kOfxParamPropType, {type});
    p->props.setString(kOfxPropName, {name});
    p->props.setString(kOfxPropLabel, {name});
    p->props.setInt(kOfxParamPropAnimates, {1});
    p->props.setInt(kOfxParamPropSecret, {0});
    p->props.setInt(kOfxParamPropEnabled, {1});
    p->props.setString(kOfxParamPropScriptName, {name});
    const std::string t = type;
    if (t == kOfxParamTypeDouble || t == kOfxParamTypeDouble2D || t == kOfxParamTypeDouble3D) {
        const int d = dimensionsOf(t);
        Property &def = p->props.at(kOfxParamPropDefault, 'd');
        def.type = 'd';
        def.doubles.assign(size_t(d), 0.0);
        p->props.props[kOfxParamPropMin] = Property{'d', {}, std::vector<double>(size_t(d), -1e9), {}, {}};
        p->props.props[kOfxParamPropMax] = Property{'d', {}, std::vector<double>(size_t(d), 1e9), {}, {}};
        p->props.setDouble(kOfxParamPropIncrement, {1.0});
        p->props.setInt(kOfxParamPropDigits, {2});
    } else if (t == kOfxParamTypeInteger || t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D || t == kOfxParamTypeBoolean
               || t == kOfxParamTypeChoice) {
        const int d = dimensionsOf(t);
        Property &def = p->props.at(kOfxParamPropDefault, 'i');
        def.type = 'i';
        def.ints.assign(size_t(d), 0);
        if (t == kOfxParamTypeInteger || t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D) {
            p->props.props[kOfxParamPropMin] = Property{'i', std::vector<int>(size_t(d), INT_MIN), {}, {}, {}};
            p->props.props[kOfxParamPropMax] = Property{'i', std::vector<int>(size_t(d), INT_MAX), {}, {}, {}};
        }
        if (t == kOfxParamTypeChoice)
            p->props.props[kOfxParamPropChoiceOption] = Property{'s', {}, {}, {}, {}};
    } else if (t == kOfxParamTypeRGB || t == kOfxParamTypeRGBA) {
        p->props.props[kOfxParamPropDefault] = Property{'d', {}, std::vector<double>(t == kOfxParamTypeRGB ? 3 : 4, t == kOfxParamTypeRGB ? 0.0 : 1.0), {}, {}};
    } else if (t == kOfxParamTypeString) {
        p->props.setString(kOfxParamPropDefault, {""});
        p->props.setString(kOfxParamPropStringMode, {kOfxParamStringIsSingleLine});
    }
    if (out)
        *out = handle(&p->props);
    return kOfxStatOK;
}
OfxStatus paramGetHandle(OfxParamSetHandle set, const char *name, OfxParamHandle *param, OfxPropertySetHandle *out)
{
    if (!set || !name || !param)
        return kOfxStatErrBadHandle;
    Param *p = paramSetOf(set)->find(name);
    if (!p)
        return kOfxStatErrUnknown;
    *param = reinterpret_cast<OfxParamHandle>(p);
    if (out)
        *out = handle(&p->props);
    return kOfxStatOK;
}
OfxStatus paramSetGetPropertySet(OfxParamSetHandle set, OfxPropertySetHandle *out)
{
    if (!set || !out)
        return kOfxStatErrBadHandle;
    *out = handle(&paramSetOf(set)->props);
    return kOfxStatOK;
}
OfxStatus paramGetPropertySet(OfxParamHandle param, OfxPropertySetHandle *out)
{
    if (!param || !out)
        return kOfxStatErrBadHandle;
    *out = handle(&paramOf(param)->props);
    return kOfxStatOK;
}

thread_local Instance *t_rendering = nullptr;

// A parameter's value at `time`: the effect's (keyframes included) while
// it renders, else the default.
OfxStatus readValue(Param *p, double time, va_list args)
{
    if (!p)
        return kOfxStatErrBadHandle;
    const ::Effect *effect = t_rendering ? t_rendering->current : nullptr;
    const std::string &t = p->type;
    auto number = [&](int d) {
        const double def = p->props.number(kOfxParamPropDefault, d, 0);
        if (!effect)
            return def;
        const QString key = dimensionsOf(t) > 1 ? keyOf(*p, d) : keyOf(*p);
        return effect->params.contains(key) ? effect->param(key, time) : def;
    };
    if (t == kOfxParamTypeDouble || t == kOfxParamTypeDouble2D || t == kOfxParamTypeDouble3D) {
        for (int d = 0; d < dimensionsOf(t); ++d)
            *va_arg(args, double *) = number(d);
    } else if (t == kOfxParamTypeInteger || t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D || t == kOfxParamTypeBoolean
               || t == kOfxParamTypeChoice) {
        for (int d = 0; d < dimensionsOf(t); ++d)
            *va_arg(args, int *) = int(std::lround(number(d)));
    } else if (t == kOfxParamTypeRGB || t == kOfxParamTypeRGBA) {
        const int n = t == kOfxParamTypeRGB ? 3 : 4;
        double rgba[4] = {p->props.number(kOfxParamPropDefault, 0, 0), p->props.number(kOfxParamPropDefault, 1, 0),
                          p->props.number(kOfxParamPropDefault, 2, 0), p->props.number(kOfxParamPropDefault, 3, 1)};
        const QString key = keyOf(*p);
        if (effect && effect->strings.contains(key)) {
            const QColor c = effect->colorAt(key, time);
            rgba[0] = c.redF();
            rgba[1] = c.greenF();
            rgba[2] = c.blueF();
        }
        for (int i = 0; i < n; ++i)
            *va_arg(args, double *) = rgba[i];
    } else if (t == kOfxParamTypeString) {
        // The default, kept alive by the param.
        Property &def = p->props.at(kOfxParamPropDefault, 's');
        if (def.strings.empty())
            def.strings.push_back("");
        *va_arg(args, char **) = const_cast<char *>(def.strings[0].c_str());
    } else {
        return kOfxStatErrUnsupported; // custom, parametric, pages, groups, buttons
    }
    return kOfxStatOK;
}
OfxStatus paramGetValue(OfxParamHandle h, ...)
{
    va_list args;
    va_start(args, h);
    const double time = t_rendering ? t_rendering->props.number("A1Time", 0, 0) : 0;
    const OfxStatus s = readValue(paramOf(h), time, args);
    va_end(args);
    return s;
}
OfxStatus paramGetValueAtTime(OfxParamHandle h, OfxTime time, ...)
{
    va_list args;
    va_start(args, time);
    const OfxStatus s = readValue(paramOf(h), time, args);
    va_end(args);
    return s;
}
OfxStatus paramGetDerivative(OfxParamHandle, OfxTime, ...) { return kOfxStatErrUnsupported; }
OfxStatus paramGetIntegral(OfxParamHandle, OfxTime, OfxTime, ...) { return kOfxStatErrUnsupported; }
// Plug-ins don't change the clip's settings from a render.
OfxStatus paramSetValue(OfxParamHandle, ...) { return kOfxStatOK; }
OfxStatus paramSetValueAtTime(OfxParamHandle, OfxTime, ...) { return kOfxStatOK; }
OfxStatus paramGetNumKeys(OfxParamHandle, unsigned int *n)
{
    if (n)
        *n = 0;
    return kOfxStatOK;
}
OfxStatus paramGetKeyTime(OfxParamHandle, unsigned int, OfxTime *) { return kOfxStatErrBadIndex; }
OfxStatus paramGetKeyIndex(OfxParamHandle, OfxTime, int, int *index)
{
    if (index)
        *index = -1;
    return kOfxStatFailed;
}
OfxStatus paramDeleteKey(OfxParamHandle, OfxTime) { return kOfxStatOK; }
OfxStatus paramDeleteAllKeys(OfxParamHandle) { return kOfxStatOK; }
OfxStatus paramCopy(OfxParamHandle, OfxParamHandle, OfxTime, const OfxRangeD *) { return kOfxStatOK; }
OfxStatus paramEditBegin(OfxParamSetHandle, const char *) { return kOfxStatOK; }
OfxStatus paramEditEnd(OfxParamSetHandle) { return kOfxStatOK; }

OfxParameterSuiteV1 parameterSuite()
{
    OfxParameterSuiteV1 s;
    s.paramDefine = paramDefine;
    s.paramGetHandle = paramGetHandle;
    s.paramSetGetPropertySet = paramSetGetPropertySet;
    s.paramGetPropertySet = paramGetPropertySet;
    s.paramGetValue = paramGetValue;
    s.paramGetValueAtTime = paramGetValueAtTime;
    s.paramGetDerivative = paramGetDerivative;
    s.paramGetIntegral = paramGetIntegral;
    s.paramSetValue = paramSetValue;
    s.paramSetValueAtTime = paramSetValueAtTime;
    s.paramGetNumKeys = paramGetNumKeys;
    s.paramGetKeyTime = paramGetKeyTime;
    s.paramGetKeyIndex = paramGetKeyIndex;
    s.paramDeleteKey = paramDeleteKey;
    s.paramDeleteAllKeys = paramDeleteAllKeys;
    s.paramCopy = paramCopy;
    s.paramEditBegin = paramEditBegin;
    s.paramEditEnd = paramEditEnd;
    return s;
}

// ---- Memory, threads, messages ----------------------------------------------------

OfxStatus memoryAlloc(void *, size_t n, void **out)
{
    if (!out)
        return kOfxStatErrBadHandle;
    *out = std::malloc(n ? n : 1);
    return *out ? kOfxStatOK : kOfxStatErrMemory;
}
OfxStatus memoryFree(void *data)
{
    std::free(data);
    return kOfxStatOK;
}

thread_local int t_threadIndex = -1;
OfxStatus multiThread(OfxThreadFunctionV1 func, unsigned int n, void *arg)
{
    if (!func)
        return kOfxStatErrBadHandle;
    n = std::max(1u, n);
    if (n == 1 || t_threadIndex >= 0) {
        // Nested calls run in place.
        for (unsigned int i = 0; i < n; ++i)
            func(i, n, arg);
        return kOfxStatOK;
    }
    std::vector<std::thread> threads;
    threads.reserve(n);
    for (unsigned int i = 0; i < n; ++i)
        threads.emplace_back([=] {
            t_threadIndex = int(i);
            func(i, n, arg);
        });
    for (std::thread &t : threads)
        t.join();
    return kOfxStatOK;
}
OfxStatus multiThreadNumCPUs(unsigned int *n)
{
    if (!n)
        return kOfxStatErrBadHandle;
    *n = std::max(1, QThread::idealThreadCount());
    return kOfxStatOK;
}
OfxStatus multiThreadIndex(unsigned int *index)
{
    if (!index)
        return kOfxStatErrBadHandle;
    *index = t_threadIndex < 0 ? 0 : unsigned(t_threadIndex);
    return kOfxStatOK;
}
int multiThreadIsSpawnedThread() { return t_threadIndex >= 0 ? 1 : 0; }
OfxStatus mutexCreate(OfxMutexHandle *mutex, int lockCount)
{
    if (!mutex)
        return kOfxStatErrBadHandle;
    auto *m = new std::recursive_mutex;
    for (int i = 0; i < lockCount; ++i)
        m->lock();
    *mutex = reinterpret_cast<OfxMutexHandle>(m);
    return kOfxStatOK;
}
OfxStatus mutexDestroy(const OfxMutexHandle mutex)
{
    delete reinterpret_cast<std::recursive_mutex *>(mutex);
    return kOfxStatOK;
}
OfxStatus mutexLock(const OfxMutexHandle mutex)
{
    if (!mutex)
        return kOfxStatErrBadHandle;
    reinterpret_cast<std::recursive_mutex *>(mutex)->lock();
    return kOfxStatOK;
}
OfxStatus mutexUnLock(const OfxMutexHandle mutex)
{
    if (!mutex)
        return kOfxStatErrBadHandle;
    reinterpret_cast<std::recursive_mutex *>(mutex)->unlock();
    return kOfxStatOK;
}
OfxStatus mutexTryLock(const OfxMutexHandle mutex)
{
    if (!mutex)
        return kOfxStatErrBadHandle;
    return reinterpret_cast<std::recursive_mutex *>(mutex)->try_lock() ? kOfxStatOK : kOfxStatFailed;
}

OfxMultiThreadSuiteV1 threadSuite()
{
    OfxMultiThreadSuiteV1 s;
    s.multiThread = multiThread;
    s.multiThreadNumCPUs = multiThreadNumCPUs;
    s.multiThreadIndex = multiThreadIndex;
    s.multiThreadIsSpawnedThread = multiThreadIsSpawnedThread;
    s.mutexCreate = mutexCreate;
    s.mutexDestroy = mutexDestroy;
    s.mutexLock = mutexLock;
    s.mutexUnLock = mutexUnLock;
    s.mutexTryLock = mutexTryLock;
    return s;
}

OfxStatus message(void *, const char *type, const char *, const char *format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format ? format : "", args);
    va_end(args);
    qInfo().noquote() << "OpenFX" << (type ? type : "") << text;
    return kOfxStatOK;
}
OfxStatus setPersistentMessage(void *, const char *type, const char *, const char *format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format ? format : "", args);
    va_end(args);
    qInfo().noquote() << "OpenFX" << (type ? type : "") << text;
    return kOfxStatOK;
}
OfxStatus clearPersistentMessage(void *) { return kOfxStatOK; }

// ---- The host ---------------------------------------------------------------------

const void *fetchSuite(OfxPropertySetHandle, const char *name, int version)
{
    static const OfxPropertySuiteV1 property = propertySuite();
    static const OfxImageEffectSuiteV1 effect = imageEffectSuite();
    static const OfxParameterSuiteV1 parameter = parameterSuite();
    static const OfxMemorySuiteV1 memory{memoryAlloc, memoryFree};
    static const OfxMultiThreadSuiteV1 threads = threadSuite();
    static const OfxMessageSuiteV1 message1{message};
    static const OfxMessageSuiteV2 message2{message, setPersistentMessage, clearPersistentMessage};
    if (!name)
        return nullptr;
    const std::string n = name;
    if (n == kOfxPropertySuite && version == 1)
        return &property;
    if (n == kOfxImageEffectSuite && version == 1)
        return &effect;
    if (n == kOfxParameterSuite && version == 1)
        return &parameter;
    if (n == kOfxMemorySuite && version == 1)
        return &memory;
    if (n == kOfxMultiThreadSuite && version == 1)
        return &threads;
    if (n == kOfxMessageSuite && version == 1)
        return &message1;
    if (n == kOfxMessageSuite && version == 2)
        return &message2;
    return nullptr; // interacts, OpenGL, progress, time line: not offered
}

OfxHost *host()
{
    static PropSet properties = [] {
        PropSet p;
        p.setString(kOfxPropType, {kOfxTypeImageEffectHost});
        p.setString(kOfxPropName, {"com.a1edit.host"});
        p.setString(kOfxPropLabel, {"A1Edit"});
        p.setInt(kOfxPropAPIVersion, {1, 4});
        p.setInt(kOfxPropVersion, {1, 0, 0});
        p.setString(kOfxPropVersionLabel, {"1.0"});
        p.setInt(kOfxImageEffectHostPropIsBackground, {0});
        p.setInt(kOfxImageEffectPropSupportsOverlays, {0});
        p.setInt(kOfxImageEffectPropSupportsMultiResolution, {0});
        p.setInt(kOfxImageEffectPropSupportsTiles, {0});
        p.setInt(kOfxImageEffectPropTemporalClipAccess, {0});
        p.setString(kOfxImageEffectPropSupportedComponents, {kOfxImageComponentRGBA});
        p.setString(kOfxImageEffectPropSupportedContexts, {kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral});
        p.setString(kOfxImageEffectPropSupportedPixelDepths, {kOfxBitDepthByte, kOfxBitDepthFloat});
        p.setInt(kOfxImageEffectPropSupportsMultipleClipDepths, {0});
        p.setInt(kOfxImageEffectPropSupportsMultipleClipPARs, {0});
        p.setInt(kOfxImageEffectPropSetableFrameRate, {0});
        p.setInt(kOfxImageEffectPropSetableFielding, {0});
        p.setInt(kOfxImageEffectInstancePropSequentialRender, {0});
        p.setInt(kOfxParamHostPropSupportsCustomInteract, {0});
        p.setInt(kOfxParamHostPropSupportsStringAnimation, {0});
        p.setInt(kOfxParamHostPropSupportsChoiceAnimation, {0});
        p.setInt(kOfxParamHostPropSupportsBooleanAnimation, {0});
        p.setInt(kOfxParamHostPropSupportsCustomAnimation, {0});
        p.setInt(kOfxParamHostPropMaxParameters, {-1});
        p.setInt(kOfxParamHostPropMaxPages, {0});
        p.setInt(kOfxParamHostPropPageRowColumnCount, {0, 0});
        return p;
    }();
    static OfxHost h{handle(&properties), fetchSuite};
    return &h;
}

OfxStatus call(Entry *e, const char *action, const void *h, PropSet *in = nullptr, PropSet *out = nullptr)
{
    if (!e->plugin || !e->plugin->mainEntry)
        return kOfxStatFailed;
    try {
        return e->plugin->mainEntry(action, h, in ? handle(in) : nullptr, out ? handle(out) : nullptr);
    } catch (...) {
        return kOfxStatErrUnknown;
    }
}

bool contains(const Property *p, const char *value)
{
    if (!p)
        return false;
    for (const std::string &s : p->strings)
        if (s == value)
            return true;
    return false;
}

// The effect definition for a described plug-in.
EffectDef definitionOf(Entry &e)
{
    EffectDef def;
    def.type = "ofx:" + e.info.identifier;
    def.name = e.info.label;
    def.category = "Video Effects/OpenFX" + (e.info.grouping.isEmpty() ? QString() : "/" + e.info.grouping);
    def.video = true;
    for (const auto &param : e.contextual.params.params) {
        const Param &p = *param;
        const PropSet &pp = p.props;
        if (pp.number(kOfxParamPropSecret, 0, 0) != 0)
            continue;
        const QString label = QString::fromStdString(pp.string(kOfxPropLabel)).isEmpty() ? QString::fromStdString(p.name)
                                                                                           : QString::fromStdString(pp.string(kOfxPropLabel));
        const std::string &t = p.type;
        const bool animates = pp.number(kOfxParamPropAnimates, 0, 1) != 0;
        auto range = [&](int d, double *lo, double *hi) {
            *lo = pp.number(kOfxParamPropDisplayMin, d, pp.number(kOfxParamPropMin, d, -1e6));
            *hi = pp.number(kOfxParamPropDisplayMax, d, pp.number(kOfxParamPropMax, d, 1e6));
            *lo = std::max(*lo, -1e6);
            *hi = std::min(*hi, 1e6);
        };
        if (t == kOfxParamTypeDouble || t == kOfxParamTypeDouble2D || t == kOfxParamTypeDouble3D || t == kOfxParamTypeInteger
            || t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D) {
            const int dims = dimensionsOf(t);
            const bool integer = t.rfind(kOfxParamTypeInteger, 0) == 0;
            static const char *axis[] = {" X", " Y", " Z"};
            for (int d = 0; d < dims; ++d) {
                double lo = 0, hi = 0;
                range(d, &lo, &hi);
                ParamDef pd;
                pd.key = dims > 1 ? keyOf(p, d) : keyOf(p);
                pd.label = dims > 1 ? label + axis[d] : label;
                pd.defaultValue = pp.number(kOfxParamPropDefault, d, 0);
                pd.min = lo;
                pd.max = hi;
                pd.step = integer ? 1 : std::max(1e-4, pp.number(kOfxParamPropIncrement, 0, (hi - lo) / 100));
                pd.decimals = integer ? 0 : int(std::clamp(pp.number(kOfxParamPropDigits, 0, 2), 0.0, 6.0));
                pd.animatable = animates;
                def.params.append(pd);
            }
        } else if (t == kOfxParamTypeBoolean) {
            def.params.append({keyOf(p), label, pp.number(kOfxParamPropDefault, 0, 0), 0, 1, 1, 0, "", {}, false});
        } else if (t == kOfxParamTypeChoice) {
            QStringList options;
            if (const Property *o = pp.find(kOfxParamPropChoiceOption))
                for (const std::string &s : o->strings)
                    options << QString::fromStdString(s);
            if (options.isEmpty())
                continue;
            def.params.append({keyOf(p), label, pp.number(kOfxParamPropDefault, 0, 0), 0, double(options.size() - 1), 1, 0, "", options, false});
        } else if (t == kOfxParamTypeRGB || t == kOfxParamTypeRGBA) {
            const QColor c = QColor::fromRgbF(float(std::clamp(pp.number(kOfxParamPropDefault, 0, 0), 0.0, 1.0)),
                                              float(std::clamp(pp.number(kOfxParamPropDefault, 1, 0), 0.0, 1.0)),
                                              float(std::clamp(pp.number(kOfxParamPropDefault, 2, 0), 0.0, 1.0)));
            def.strings.append({keyOf(p), label, c.name(), "color", {}});
        }
    }
    return def;
}

// Copies a descriptor's clips and params into a fresh instance.
std::unique_ptr<Instance> instantiate(Entry &e)
{
    auto in = std::make_unique<Instance>();
    in->entry = &e;
    in->props = e.contextual.props;
    in->props.setString(kOfxPropType, {kOfxTypeImageEffectInstance});
    in->props.setString(kOfxImageEffectPropContext, {e.info.context.toStdString()});
    in->props.setPointer(kOfxPropInstanceData, nullptr);
    in->props.setInt(kOfxPropIsInteractive, {0});
    in->props.setDouble(kOfxImageEffectPropProjectSize, {1920, 1080});
    in->props.setDouble(kOfxImageEffectPropProjectExtent, {1920, 1080});
    in->props.setDouble(kOfxImageEffectPropProjectOffset, {0, 0});
    in->props.setDouble(kOfxImageEffectPropProjectPixelAspectRatio, {1.0});
    in->props.setDouble(kOfxImageEffectInstancePropEffectDuration, {1e6});
    in->props.setDouble(kOfxImageEffectPropFrameRate, {30});
    in->props.setInt(kOfxImageEffectInstancePropSequentialRender, {0});
    in->params.owner = in.get();
    for (const auto &p : e.contextual.params.params) {
        in->params.params.push_back(std::make_unique<Param>(*p));
    }
    for (const auto &c : e.contextual.clips) {
        in->clips.push_back(std::make_unique<ClipHandle>(*c));
        ClipHandle &clip = *in->clips.back();
        clip.owner = in.get();
        clip.props.setString(kOfxImageEffectPropComponents, {kOfxImageComponentRGBA});
        clip.props.setString(kOfxImageClipPropUnmappedComponents, {kOfxImageComponentRGBA});
        clip.props.setString(kOfxImageEffectPropPixelDepth, {e.info.floatOnly ? kOfxBitDepthFloat : kOfxBitDepthByte});
        clip.props.setString(kOfxImageClipPropUnmappedPixelDepth, {e.info.floatOnly ? kOfxBitDepthFloat : kOfxBitDepthByte});
        clip.props.setString(kOfxImageEffectPropPreMultiplication, {kOfxImagePreMultiplied});
        clip.props.setDouble(kOfxImagePropPixelAspectRatio, {1.0});
        clip.props.setDouble(kOfxImageEffectPropFrameRate, {30});
        clip.props.setDouble(kOfxImageEffectPropUnmappedFrameRate, {30});
        clip.props.setDouble(kOfxImageEffectPropFrameRange, {0, 1e6});
        clip.props.setDouble(kOfxImageEffectPropUnmappedFrameRange, {0, 1e6});
        clip.props.setString(kOfxImageClipPropFieldOrder, {kOfxImageFieldNone});
        clip.props.setInt(kOfxImageClipPropConnected, {clip.name == kOfxImageEffectSimpleSourceClipName || clip.name == kOfxImageEffectOutputClipName});
        clip.props.setInt(kOfxImageClipPropContinuousSamples, {0});
    }
    return in;
}

QSet<QString> &scannedFiles()
{
    static QSet<QString> files;
    return files;
}

// The .ofx binaries in a bundle folder for this platform.
QStringList binariesIn(const QString &bundle)
{
#if defined(Q_OS_WIN)
    const QStringList arch{"Win64"};
#elif defined(Q_OS_MACOS)
    const QStringList arch{"MacOS"};
#elif defined(Q_PROCESSOR_ARM_64)
    const QStringList arch{"Linux-aarch64", "Linux-arm-64", "Linux-arm64"};
#else
    const QStringList arch{"Linux-x86-64", "Linux-x86_64"};
#endif
    QStringList out;
    for (const QString &a : arch) {
        QDir dir(bundle + "/Contents/" + a);
        for (const QString &f : dir.entryList({"*.ofx"}, QDir::Files))
            out << dir.filePath(f);
    }
    return out;
}

void loadBinary(const QString &file, QVector<EffectDef> *defs)
{
    auto *lib = new QLibrary(file);
    if (!lib->load()) {
        qInfo().noquote() << "OpenFX: couldn't load" << file << lib->errorString();
        delete lib;
        return;
    }
    using Count = int (*)();
    using Get = OfxPlugin *(*)(int);
    const auto count = reinterpret_cast<Count>(lib->resolve("OfxGetNumberOfPlugins"));
    const auto get = reinterpret_cast<Get>(lib->resolve("OfxGetPlugin"));
    if (!count || !get) {
        lib->unload();
        delete lib;
        return;
    }
    // Kept loaded for the life of the program (plug-ins hold the host).
    const int n = count();
    for (int i = 0; i < n && i < 1024; ++i) {
        OfxPlugin *plugin = get(i);
        if (!plugin || !plugin->pluginApi || std::strcmp(plugin->pluginApi, kOfxImageEffectPluginApi) != 0 || plugin->apiVersion != 1)
            continue;
        auto e = std::make_unique<Entry>();
        e->file = file;
        e->plugin = plugin;
        e->info.file = file;
        e->info.identifier = QString::fromLatin1(plugin->pluginIdentifier);
        if (entryFor("ofx:" + e->info.identifier))
            continue;
        if (plugin->setHost)
            plugin->setHost(host());
        if (const OfxStatus loaded = call(e.get(), kOfxActionLoad, nullptr); loaded != kOfxStatOK && loaded != kOfxStatReplyDefault)
            continue;
        Instance &d = e->descriptor;
        d.entry = e.get();
        d.props.setString(kOfxPropType, {kOfxTypeImageEffect});
        d.props.setString(kOfxPropLabel, {plugin->pluginIdentifier});
        d.props.setString(kOfxImageEffectPluginPropGrouping, {""});
        d.props.setString(kOfxImageEffectPropSupportedContexts, {});
        d.props.setString(kOfxImageEffectPropSupportedPixelDepths, {});
        d.props.setString(kOfxImageEffectPluginRenderThreadSafety, {kOfxImageEffectRenderInstanceSafe});
        d.params.owner = &d;
        const OfxStatus described = call(e.get(), kOfxActionDescribe, reinterpret_cast<OfxImageEffectHandle>(&d));
        if (described != kOfxStatOK && described != kOfxStatReplyDefault)
            continue;
        const Property *contexts = d.props.find(kOfxImageEffectPropSupportedContexts);
        const char *context = contains(contexts, kOfxImageEffectContextFilter)    ? kOfxImageEffectContextFilter
                              : contains(contexts, kOfxImageEffectContextGeneral) ? kOfxImageEffectContextGeneral
                                                                                  : nullptr;
        if (!context)
            continue; // generators, transitions, retimers: not effects here
        const Property *depths = d.props.find(kOfxImageEffectPropSupportedPixelDepths);
        e->info.floatOnly = !contains(depths, kOfxBitDepthByte) && contains(depths, kOfxBitDepthFloat);
        if (!contains(depths, kOfxBitDepthByte) && !contains(depths, kOfxBitDepthFloat))
            continue; // 16-bit or half only
        e->info.context = context;
        e->info.label = QString::fromStdString(d.props.string(kOfxPropLabel));
        e->info.grouping = QString::fromStdString(d.props.string(kOfxImageEffectPluginPropGrouping));
        Instance &c = e->contextual;
        c = Instance();
        c.entry = e.get();
        c.props = d.props;
        c.params.owner = &c;
        PropSet in;
        in.setString(kOfxImageEffectPropContext, {context});
        const OfxStatus inContext = call(e.get(), kOfxImageEffectActionDescribeInContext, reinterpret_cast<OfxImageEffectHandle>(&c), &in);
        if (inContext != kOfxStatOK && inContext != kOfxStatReplyDefault)
            continue;
        if (!c.clip(kOfxImageEffectOutputClipName) || !c.clip(kOfxImageEffectSimpleSourceClipName))
            continue;
        if (defs)
            defs->append(definitionOf(*e));
        QMutexLocker locker(&g_scanLock);
        entries().push_back(std::move(e));
    }
}

}

QStringList folders()
{
    QStringList list;
    for (const QString &p : qEnvironmentVariable("OFX_PLUGIN_PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        list << p;
#if defined(Q_OS_WIN)
    list << qEnvironmentVariable("CommonProgramFiles", "C:/Program Files/Common Files") + "/OFX/Plugins";
#elif defined(Q_OS_MACOS)
    list << "/Library/OFX/Plugins";
#else
    list << "/usr/OFX/Plugins";
#endif
    list << QDir::homePath() + "/OFX/Plugins";
    return list;
}

QVector<EffectDef> scan(const QStringList &folders)
{
    QVector<EffectDef> defs;
    for (const QString &folder : folders) {
        if (!QFileInfo(folder).isDir())
            continue;
        QDirIterator it(folder, {"*.ofx.bundle"}, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString bundle = it.next();
            for (const QString &file : binariesIn(bundle)) {
                const QString canonical = QFileInfo(file).canonicalFilePath();
                if (scannedFiles().contains(canonical))
                    continue;
                scannedFiles().insert(canonical);
                loadBinary(file, &defs);
            }
        }
    }
    return defs;
}

bool isPlugin(const QString &type) { return type.startsWith("ofx:"); }

QVector<Plugin> known()
{
    QVector<Plugin> list;
    QMutexLocker locker(&g_scanLock);
    for (auto &e : entries())
        list.append(e->info);
    return list;
}

bool render(const Effect &effect, QImage &image, double time, double fps)
{
    Entry *e = entryFor(effect.type);
    if (!e || image.isNull())
        return false;
    std::lock_guard<std::mutex> guard(e->lock);
    if (!e->created) {
        e->created = true;
        e->instance = instantiate(*e);
        const OfxStatus s = call(e, kOfxActionCreateInstance, reinterpret_cast<OfxImageEffectHandle>(e->instance.get()));
        if (s != kOfxStatOK && s != kOfxStatReplyDefault) {
            qInfo().noquote() << "OpenFX:" << e->info.identifier << "wouldn't create an instance";
            e->instance.reset();
        }
    }
    Instance *in = e->instance.get();
    if (!in)
        return false;
    QImage source = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    const int w = source.width(), h = source.height();
    in->width = w;
    in->height = h;
    in->floats = e->info.floatOnly;
    in->fps = fps;
    in->current = &effect;
    in->props.setDouble("A1Time", {time});
    in->props.setDouble(kOfxImageEffectPropProjectSize, {double(w), double(h)});
    in->props.setDouble(kOfxImageEffectPropProjectExtent, {double(w), double(h)});
    in->props.setDouble(kOfxImageEffectPropFrameRate, {fps});
    QImage output(w, h, QImage::Format_RGBA8888_Premultiplied);
    output.fill(Qt::transparent);
    std::vector<float> floatIn, floatOut;
    if (in->floats) {
        floatIn.resize(size_t(w) * h * 4);
        floatOut.assign(size_t(w) * h * 4, 0.0f);
        for (int y = 0; y < h; ++y) {
            const uchar *s = source.constScanLine(y);
            float *d = floatIn.data() + size_t(y) * w * 4;
            for (int i = 0; i < w * 4; ++i)
                d[i] = s[i] / 255.0f;
        }
        in->source = floatIn.data();
        in->output = floatOut.data();
        in->rowBytes = w * 16;
    } else {
        in->source = source.bits();
        in->output = output.bits();
        in->rowBytes = int(source.bytesPerLine());
        if (output.bytesPerLine() != source.bytesPerLine())
            return false;
    }
    PropSet range;
    range.setDouble(kOfxImageEffectPropFrameRange, {time, time});
    range.setDouble(kOfxImageEffectPropFrameStep, {1.0});
    range.setInt(kOfxPropIsInteractive, {0});
    range.setDouble(kOfxImageEffectPropRenderScale, {1.0, 1.0});
    range.setInt(kOfxImageEffectPropSequentialRenderStatus, {0});
    range.setInt(kOfxImageEffectPropInteractiveRenderStatus, {0});
    PropSet args;
    args.setDouble(kOfxPropTime, {time});
    args.setString(kOfxImageEffectPropFieldToRender, {kOfxImageFieldNone});
    args.setInt(kOfxImageEffectPropRenderWindow, {0, 0, w, h});
    args.setDouble(kOfxImageEffectPropRenderScale, {1.0, 1.0});
    args.setInt(kOfxImageEffectPropSequentialRenderStatus, {0});
    args.setInt(kOfxImageEffectPropInteractiveRenderStatus, {0});
    args.setInt(kOfxImageEffectPropRenderQualityDraft, {0});
    const auto handle = reinterpret_cast<OfxImageEffectHandle>(in);
    t_rendering = in;
    call(e, kOfxImageEffectActionBeginSequenceRender, handle, &range);
    const OfxStatus status = call(e, kOfxImageEffectActionRender, handle, &args);
    call(e, kOfxImageEffectActionEndSequenceRender, handle, &range);
    t_rendering = nullptr;
    in->current = nullptr;
    in->source = in->output = nullptr;
    if (status != kOfxStatOK)
        return false;
    if (in->floats) {
        for (int y = 0; y < h; ++y) {
            const float *s = floatOut.data() + size_t(y) * w * 4;
            uchar *d = output.scanLine(y);
            for (int i = 0; i < w * 4; ++i)
                d[i] = uchar(std::clamp(std::lround(s[i] * 255.0f), 0L, 255L));
        }
    }
    image = output;
    return true;
}

}
