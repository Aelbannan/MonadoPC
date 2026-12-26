// Texture and palette objects. They only describe an image in memory, so they do
// not depend on the graphics backend; GXLoadTexObj and GXLoadTlut do.

#include "gx_tex_obj.hpp"

#include <algorithm>
#include <cstring>

using monado::gx::TexObjData;
using monado::gx::TlutObjData;

namespace {

// Load and store the private layout of an opaque GX object
template <typename T, typename Obj>
T load(const Obj* obj) {
    static_assert(sizeof(T) <= sizeof(Obj), "layout does not fit the public object");
    T data;
    std::memcpy(&data, obj, sizeof(T));
    return data;
}

template <typename T, typename Obj>
void store(Obj* obj, const T& data) {
    static_assert(sizeof(T) <= sizeof(Obj), "layout does not fit the public object");
    std::memcpy(obj, &data, sizeof(T));
}

void packPointer(u32 (&out)[2], const void* ptr) {
    const u64 bits = reinterpret_cast<uintptr_t>(ptr);
    out[0] = static_cast<u32>(bits);
    out[1] = static_cast<u32>(bits >> 32);
}

u32 log2Floor(u32 value) {
    u32 result = 0;
    while (value >>= 1) {
        result++;
    }
    return result;
}

GXTexFilter sanitizeMagFilter(GXTexFilter filter) {
    return filter == GX_LINEAR ? GX_LINEAR : GX_NEAR;
}

} // namespace

TexObjData monado::gx::readTexObj(const GXTexObj* obj) {
    return load<TexObjData>(obj);
}

TlutObjData monado::gx::readTlutObj(const GXTlutObj* obj) {
    return load<TlutObjData>(obj);
}

extern "C" {

void GXInitTexObj(GXTexObj* obj, void* image, u16 width, u16 height, GXTexFmt format,
                  GXTexWrapMode wrapS, GXTexWrapMode wrapT, GXBool mipmap) {
    TexObjData tex = {};
    packPointer(tex.image, image);
    tex.width = width;
    tex.height = height;
    tex.format = static_cast<u8>(format);
    tex.wrapS = static_cast<u8>(wrapS);
    tex.wrapT = static_cast<u8>(wrapT);
    tex.magFilter = GX_LINEAR;
    tex.minFilter = GX_LINEAR;
    tex.edgeLod = GX_TRUE;

    if (mipmap) {
        const u32 fmt = static_cast<u32>(format);
        const bool indexed = fmt >= GX_TF_C4 && fmt <= GX_TF_C14X2;
        tex.mipmap = GX_TRUE;
        tex.minFilter = indexed ? GX_LIN_MIP_NEAR : GX_LIN_MIP_LIN;
        tex.maxLod = static_cast<u8>(log2Floor(std::max(width, height)) * 16);
    }

    std::memset(obj, 0, sizeof(*obj));
    store(obj, tex);
}

void GXInitTexObjCI(GXTexObj* obj, void* image, u16 width, u16 height, GXTexFmt format,
                    GXTexWrapMode wrapS, GXTexWrapMode wrapT, GXBool mipmap, u32 tlut) {
    GXInitTexObj(obj, image, width, height, format, wrapS, wrapT, mipmap);
    GXInitTexObjTlut(obj, tlut);
}

void GXInitTexObjLOD(GXTexObj* obj, GXTexFilter minFilter, GXTexFilter magFilter, f32 minLod,
                     f32 maxLod, f32 lodBias, GXBool biasClamp, GXBool edgeLod,
                     GXAnisotropy anisotropy) {
    if (lodBias < -4.0f) {
        lodBias = -4.0f;
    } else if (lodBias >= 4.0f) {
        lodBias = 3.99f;
    }

    TexObjData tex = load<TexObjData>(obj);
    tex.minFilter = static_cast<u8>(minFilter);
    tex.magFilter = static_cast<u8>(sanitizeMagFilter(magFilter));
    tex.minLod = static_cast<u8>(16.0f * std::clamp(minLod, 0.0f, 10.0f));
    tex.maxLod = static_cast<u8>(16.0f * std::clamp(maxLod, 0.0f, 10.0f));
    tex.lodBias = static_cast<s8>(32.0f * lodBias);
    tex.biasClamp = biasClamp != GX_FALSE;
    tex.edgeLod = edgeLod != GX_FALSE;
    tex.anisotropy = static_cast<u8>(anisotropy);
    store(obj, tex);
}

void GXInitTexObjFilter(GXTexObj* obj, GXTexFilter minFilter, GXTexFilter magFilter) {
    TexObjData tex = load<TexObjData>(obj);
    tex.minFilter = static_cast<u8>(minFilter);
    tex.magFilter = static_cast<u8>(sanitizeMagFilter(magFilter));
    store(obj, tex);
}

void GXInitTexObjTlut(GXTexObj* obj, u32 tlut) {
    TexObjData tex = load<TexObjData>(obj);
    tex.tlut = tlut;
    store(obj, tex);
}

void GXGetTexObjLODAll(const GXTexObj* obj, GXTexFilter* minFilter, GXTexFilter* magFilter,
                       f32* minLod, f32* maxLod, f32* lodBias, GXBool* biasClamp,
                       GXBool* edgeLod, GXAnisotropy* anisotropy) {
    const TexObjData tex = load<TexObjData>(obj);
    *minFilter = static_cast<GXTexFilter>(tex.minFilter);
    *magFilter = static_cast<GXTexFilter>(tex.magFilter);
    *minLod = tex.minLod / 16.0f;
    *maxLod = tex.maxLod / 16.0f;
    *lodBias = tex.lodBias / 32.0f;
    *biasClamp = tex.biasClamp;
    *edgeLod = tex.edgeLod;
    *anisotropy = static_cast<GXAnisotropy>(tex.anisotropy);
}

u16 GXGetTexObjWidth(const GXTexObj* obj) {
    return load<TexObjData>(obj).width;
}

u16 GXGetTexObjHeight(const GXTexObj* obj) {
    return load<TexObjData>(obj).height;
}

GXTexFmt GXGetTexObjFmt(const GXTexObj* obj) {
    return static_cast<GXTexFmt>(load<TexObjData>(obj).format);
}

GXTexWrapMode GXGetTexObjWrapS(GXTexObj* obj) {
    return static_cast<GXTexWrapMode>(load<TexObjData>(obj).wrapS);
}

GXTexWrapMode GXGetTexObjWrapT(GXTexObj* obj) {
    return static_cast<GXTexWrapMode>(load<TexObjData>(obj).wrapT);
}

u32 GXGetTexObjTlut(GXTexObj* obj) {
    return load<TexObjData>(obj).tlut;
}

void GXInitTlutObj(GXTlutObj* obj, const void* lut, GXTlutFmt format, u16 entries) {
    TlutObjData tlut = {};
    packPointer(tlut.lut, lut);
    tlut.entries = entries;
    tlut.format = static_cast<u16>(format);
    store(obj, tlut);
}

} // extern "C"
