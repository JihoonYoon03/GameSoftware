#include "stdafx.h"
#include <windows.h>
#include "Drawing.h"
#include "Game.h"
#include "Level.h"
#include "Monitoring/Monitor.h"
#include "ResourceAssets.h"
#include "Scene.h"

#include "Dependencies/glew/include/GL/glew.h"
#include "Profiler.h"
#include "RenderAssets.h"
#include "RenderCache.h"
#include "RenderQueue.h"
#include "Renderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#pragma comment(lib, "opengl32.lib")

namespace
{
const char *kFullscreenVertexBody = R"GLSL(
out vec2 uv;
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    gl_Position = vec4(pos, 0.0, 1.0);
    uv = pos * 0.5 + 0.5;
}
)GLSL";

const char *kBloomDownFragmentBody = R"GLSL(
uniform sampler2D srcTex;
uniform vec2 texel;
uniform int prefilter;
in vec2 uv;
out vec4 fragColor;
vec3 extractBright(vec3 c) {
    vec3 lin = pow(max(c, vec3(0.0)), vec3(2.2));
    float peak = max(lin.r, max(lin.g, lin.b));
    float soft = smoothstep(0.72, 1.42, peak);
    return min(lin * soft, vec3(6.0));
}
void main() {
    vec3 c0 = texture(srcTex, uv).rgb;
    vec3 c1 = texture(srcTex, clamp(uv + vec2(-texel.x, -texel.y), vec2(0.001), vec2(0.999))).rgb;
    vec3 c2 = texture(srcTex, clamp(uv + vec2( texel.x, -texel.y), vec2(0.001), vec2(0.999))).rgb;
    vec3 c3 = texture(srcTex, clamp(uv + vec2(-texel.x,  texel.y), vec2(0.001), vec2(0.999))).rgb;
    vec3 c4 = texture(srcTex, clamp(uv + vec2( texel.x,  texel.y), vec2(0.001), vec2(0.999))).rgb;
    if (prefilter != 0) {
        c0 = extractBright(c0);
        c1 = extractBright(c1);
        c2 = extractBright(c2);
        c3 = extractBright(c3);
        c4 = extractBright(c4);
    }
    fragColor = vec4(c0 * 0.40 + (c1 + c2 + c3 + c4) * 0.15, 1.0);
}
)GLSL";

const char *kBloomUpFragmentBody = R"GLSL(
uniform sampler2D srcTex;
uniform vec2 texel;
in vec2 uv;
out vec4 fragColor;
void main() {
    vec2 d = texel * 1.35;
    vec3 sum = texture(srcTex, uv).rgb * 4.0;
    sum += (texture(srcTex, clamp(uv + vec2(d.x, 0.0), vec2(0.001), vec2(0.999))).rgb +
            texture(srcTex, clamp(uv - vec2(d.x, 0.0), vec2(0.001), vec2(0.999))).rgb +
            texture(srcTex, clamp(uv + vec2(0.0, d.y), vec2(0.001), vec2(0.999))).rgb +
            texture(srcTex, clamp(uv - vec2(0.0, d.y), vec2(0.001), vec2(0.999))).rgb) * 2.0;
    sum += texture(srcTex, clamp(uv + vec2( d.x,  d.y), vec2(0.001), vec2(0.999))).rgb +
           texture(srcTex, clamp(uv + vec2(-d.x,  d.y), vec2(0.001), vec2(0.999))).rgb +
           texture(srcTex, clamp(uv + vec2( d.x, -d.y), vec2(0.001), vec2(0.999))).rgb +
           texture(srcTex, clamp(uv + vec2(-d.x, -d.y), vec2(0.001), vec2(0.999))).rgb;
    fragColor = vec4(sum * (1.0 / 16.0), 1.0);
}
)GLSL";

const char *kPostFragmentBody = R"GLSL(
uniform sampler2D scene;
uniform sampler2D sceneDepth;
uniform sampler2D bloomTex;
uniform int hasBloom;
uniform vec2 texel;
uniform float clockTime;
uniform int pixelMode;
uniform float exposure;
uniform vec3 uAltitudeFx;
uniform vec4 uAtmosphereColor;
uniform vec3 uColorGrade;
uniform vec4 uPostParams;
in vec2 uv;
out vec4 fragColor;
vec3 brightFallback(vec2 p) {
    vec3 c = texture(scene, clamp(p, vec2(0.001), vec2(0.999))).rgb;
    vec3 lin = pow(max(c, vec3(0.0)), vec3(2.2));
    float lum = max(lin.r, max(lin.g, lin.b));
    return lin * smoothstep(0.74, 1.32, lum);
}
vec3 acesFilmic(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
void main() {
    vec2 sampleUv = pixelMode != 0 ? (floor(uv / texel) + 0.5) * texel : uv;
    vec3 color = texture(scene, sampleUv).rgb;
    float centerDepth = texture(sceneDepth, sampleUv).r;
    float contactAo = 1.0;
    if (pixelMode == 0 && centerDepth < 0.999 && uAltitudeFx.x < 0.45 && uPostParams.x > 0.001) {
        // Deterministic depth-based contact ambient occlusion grounds buildings, curbs, vehicles & characters.
        vec2 aoOff[8] = vec2[8](
            vec2( 2.2,  0.6), vec2(-2.2, -0.6), vec2(-0.6,  2.2), vec2( 0.6, -2.2),
            vec2( 4.2,  3.4), vec2(-4.2, -3.4), vec2(-3.4,  4.2), vec2( 3.4, -4.2));
        float occ = 0.0;
        for (int k = 0; k < 8; ++k) {
            vec2 tapUv = clamp(sampleUv + aoOff[k] * texel, vec2(0.001), vec2(0.999));
            float d = texture(sceneDepth, tapUv).r;
            float dz = centerDepth - d;
            float nearMask = smoothstep(0.000038, 0.00018, dz);
            float rangeMask = 1.0 - smoothstep(0.00048, 0.00155, dz);
            occ += nearMask * rangeMask * (k < 4 ? 0.16 : 0.10);
        }
        contactAo = 1.0 - clamp(occ * uPostParams.x, 0.0, 0.28);
    }
    if (pixelMode == 0 && uAltitudeFx.x > 0.001) {
        float depthBelow = smoothstep(uAltitudeFx.y - 0.00015, uAltitudeFx.y + 0.00045, centerDepth);
        vec2 fromCraft = (sampleUv - vec2(0.5, 0.43)) * vec2(1.6, 1.0);
        float outsideCraft = smoothstep(0.11, 0.24, length(fromCraft));
        float blurMask = max(depthBelow, outsideCraft * 0.72) * uAltitudeFx.x;
        if (blurMask > 0.005) {
            float radius = blurMask * 5.2;
            vec3 acc = color * 0.20;
            vec2 off[8] = vec2[8](
                vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
                vec2(0.707, 0.707), vec2(-0.707, 0.707), vec2(0.707, -0.707), vec2(-0.707, -0.707));
            for (int k = 0; k < 8; ++k) {
                vec2 u1 = clamp(sampleUv + off[k] * texel * radius, vec2(0.001), vec2(0.999));
                vec2 u2 = clamp(sampleUv + off[k] * texel * (radius * 0.5), vec2(0.001), vec2(0.999));
                acc += texture(scene, u1).rgb * 0.045 + texture(scene, u2).rgb * 0.055;
            }
            color = mix(color, acc, clamp(blurMask * 1.15, 0.0, 1.0));
            color = mix(color, uAtmosphereColor.rgb, clamp(blurMask * 0.26, 0.0, 0.34));
        }
    }
    vec3 lin = pow(max(color, vec3(0.0)), vec3(2.2));
    // Preserve bright HDR emissives from AO darkening so neon and headlights stay luminous.
    float emissiveProtect = smoothstep(0.95, 1.55, max(lin.r, max(lin.g, lin.b)));
    lin *= mix(contactAo, 1.0, emissiveProtect);
    if (pixelMode == 0 && uAtmosphereColor.w > 0.001 && centerDepth < 0.999) {
        // Gentle horizon aerial perspective tinted by the active planet's atmosphere.
        float horizonGrad = smoothstep(0.46, 1.0, sampleUv.y);
        float mist = clamp(horizonGrad * uAtmosphereColor.w * 0.42, 0.0, 0.16);
        vec3 atmoLin = pow(max(uAtmosphereColor.rgb, vec3(0.0)), vec3(2.2));
        lin = mix(lin, atmoLin * 0.85, mist * (1.0 - emissiveProtect * 0.75));
    }
    vec3 bloom = vec3(0.0);
    if (pixelMode == 0) {
        if (hasBloom != 0) {
            bloom = texture(bloomTex, uv).rgb * uPostParams.y;
        } else {
            for (int i = 1; i <= 3; ++i) {
                vec2 d = texel * float(i * 2);
                vec2 dg = d * 0.7071;
                float weight = float(4 - i);
                bloom += (brightFallback(uv + vec2(d.x, 0.0)) + brightFallback(uv - vec2(d.x, 0.0)) +
                          brightFallback(uv + vec2(0.0, d.y)) + brightFallback(uv - vec2(0.0, d.y))) * weight;
                bloom += (brightFallback(uv + dg) + brightFallback(uv - dg) +
                          brightFallback(uv + vec2(dg.x, -dg.y)) + brightFallback(uv + vec2(-dg.x, dg.y))) * (weight * 0.65);
            }
            bloom *= 0.011;
        }
    }
    lin += bloom;
    lin *= uColorGrade * max(0.5, exposure);
    vec3 mapped = acesFilmic(lin);
    float luma = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    mapped = clamp(mix(vec3(luma), mapped, uPostParams.z), 0.0, 1.0);
    color = pow(mapped, vec3(1.0 / 2.2));
    vec2 p = sampleUv * 2.0 - 1.0;
    color *= 1.0 - 0.11 * dot(p, p);
    float noise = fract(sin(dot(uv + fract(clockTime * 0.07), vec2(12.9898, 78.233))) * 43758.5453);
    fragColor = vec4(color + (pixelMode != 0 ? 0.0 : (noise - 0.5) * 0.005), 1.0);
}
)GLSL";

const char *kMeshVertexSsboBody = R"GLSL(
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec2 vertexOctNormal;
layout(location = 2) in vec4 vertexColor;
layout(location = 3) in vec4 vertexInfo;
layout(location = 4) in vec4 instanceAnchor;
layout(location = 5) in vec4 instanceScale;
layout(location = 6) in vec4 instanceRotation;
layout(location = 7) in vec4 instanceBody;
layout(location = 8) in vec4 instanceAccent;
layout(location = 9) in vec4 instanceEmission;
layout(location = 10) in vec4 instanceFinish;
layout(location = 11) in vec4 instanceTranslation;
layout(location = 12) in vec4 vertexJoints;
layout(location = 13) in vec4 vertexWeights;
layout(location = 14) in vec2 vertexUv;
layout(std430, binding = 0) readonly buffer BonePalettes {
    mat4 boneMatrices[];
};
uniform mat4 mvp;
uniform int shadowPass;
uniform int imported;
uniform vec2 shadowJitter;
uniform vec2 shadowSlope;
uniform vec3 uProjectionBasis;
uniform vec4 uWorldOrigin;
uniform float hologramTime;
out vec3 normal;
out vec3 localPosition;
out vec3 modelPosition;
out vec3 orientedPosition;
out vec3 fragIsoPos;
out vec4 tint;
out vec4 finish;
out float surface;
out float coverage;
out float holographic;
out vec2 meshUv;
out float hasAuthoredUv;
flat out int materialLayer;
vec3 decodeOctNormal(vec2 e) {
    vec3 v = vec3(e.xy, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0) {
        v.xy = (1.0 - abs(v.yx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
    }
    return normalize(v);
}
mat3 rotation(vec3 a) {
    float c = cos(a.x), s = sin(a.x), p = cos(a.y), q = sin(a.y), r = cos(a.z), t = sin(a.z);
    return mat3(c, s, 0., -s, c, 0., 0., 0., 1.) *
           mat3(p, 0., -q, 0., 1., 0., q, 0., p) *
           mat3(1., 0., 0., 0., r, t, 0., -t, r);
}
void main() {
    int j = int(vertexInfo.y + 0.5);
    mat3 rotate = rotation(instanceRotation.xyz);
    vec3 pos = vertexPosition;
    vec3 nrm = decodeOctNormal(vertexOctNormal);
    int boneBase = int(floor(instanceRotation.w + 0.5));
    if (boneBase >= 0) {
        mat4 skin = boneMatrices[boneBase + int(vertexJoints.x + 0.5)] * vertexWeights.x;
        if (vertexWeights.y > 0.0) skin += boneMatrices[boneBase + int(vertexJoints.y + 0.5)] * vertexWeights.y;
        if (vertexWeights.z > 0.0) skin += boneMatrices[boneBase + int(vertexJoints.z + 0.5)] * vertexWeights.z;
        if (vertexWeights.w > 0.0) skin += boneMatrices[boneBase + int(vertexJoints.w + 0.5)] * vertexWeights.w;
        pos = (skin * vec4(vertexPosition, 1.0)).xyz;
        nrm = mat3(skin) * nrm;
    }
    modelPosition = pos * instanceScale.xyz;
    orientedPosition = rotate * modelPosition;
    vec3 p = orientedPosition + instanceTranslation.xyz;
    vec3 safeScale = mix(instanceScale.xyz, vec3(1.0), lessThan(abs(instanceScale.xyz), vec3(1e-5)));
    normal = normalize(rotate * (nrm / safeScale));
    localPosition = p;
    surface = vertexInfo.z;
    meshUv = vertexUv;
    int uvFlags = int(vertexInfo.w + 0.5);
    hasAuthoredUv = float(uvFlags & 1);
    materialLayer = (uvFlags >> 1) - 1;
    tint = vertexColor;
    if (vertexInfo.x > 2.5) tint *= instanceEmission;
    else if (vertexInfo.x > 1.5) tint *= instanceAccent;
    else if (vertexInfo.x > 0.5) tint *= instanceBody;
    else tint.a *= instanceBody.a;
    finish = instanceFinish;
    coverage = instanceBody.a;
    holographic = instanceAnchor.w;
    if (holographic > 0.5) {
        tint.rgb = mix(tint.rgb, vec3(0.22, 0.72, 1.0), 0.6) * (1.15 + 0.08 * sin(hologramTime));
        tint.a *= 0.64;
        coverage = 0.64;
    }
    if (vertexInfo.x > 2.5) surface = 4.0;
    float vertHeight = p.z;
    if (shadowPass != 0) {
        float ground = instanceTranslation.w;
        p.xy += shadowSlope * max(0.0, p.z - ground);
        p.z = ground;
    }
    vec2 screen;
    float depth;
    if (uProjectionBasis.z > 0.5) {
        // First-person eye-level front-on camera for NPC upper-body close-up dialogue.
        screen = instanceAnchor.xy + vec2(p.x * 52.0, -p.z * 52.0);
        fragIsoPos = vec3(screen.x, screen.y + vertHeight * 44.0, vertHeight);
        depth = instanceAnchor.z + p.y * 52.0;
    } else {
        float isoY = uProjectionBasis.x > 1.0 ? uProjectionBasis.x : 18.0;
        float isoZ = uProjectionBasis.y > 1.0 ? uProjectionBasis.y : 44.0;
        screen = instanceAnchor.xy + vec2((p.x - p.y) * 36.0, (p.x + p.y) * isoY - p.z * isoZ);
        fragIsoPos = vec3(screen.x, screen.y + vertHeight * isoZ, vertHeight);
        depth = instanceAnchor.z + (p.x + p.y) * 36.0 + p.z * (72.0 * isoY / max(isoZ, 1.0));
    }
    if (shadowPass != 0) {
        screen += shadowJitter;
        depth = -7000.0;
    }
    gl_Position = mvp * vec4(screen, depth, 1.0);
    int visFlags = int(floor(instanceScale.w + 0.5));
    bool instArmed = (visFlags & 1) != 0;
    bool hiddenSlot = (j == 2 && (visFlags & 2) != 0) ||
                      (j == 3 && (visFlags & 4) != 0) ||
                      (j == 4 && (visFlags & 8) != 0);
    if (((imported != 0 ? j == 1 : j == 10) && !instArmed) || hiddenSlot || (shadowPass != 0 && finish.w < 0.5)) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    }
}
)GLSL";

const char *kMeshVertexUniformBody = R"GLSL(
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec2 vertexOctNormal;
layout(location = 2) in vec4 vertexColor;
layout(location = 3) in vec4 vertexInfo;
layout(location = 4) in vec4 instanceAnchor;
layout(location = 5) in vec4 instanceScale;
layout(location = 6) in vec4 instanceRotation;
layout(location = 7) in vec4 instanceBody;
layout(location = 8) in vec4 instanceAccent;
layout(location = 9) in vec4 instanceEmission;
layout(location = 10) in vec4 instanceFinish;
layout(location = 11) in vec4 instanceTranslation;
layout(location = 12) in vec4 vertexJoints;
layout(location = 13) in vec4 vertexWeights;
layout(location = 14) in vec2 vertexUv;
uniform mat4 mvp;
uniform mat4 bones[72];
uniform int useBones;
uniform int armed;
uniform int shadowPass;
uniform int imported;
uniform vec2 shadowJitter;
uniform vec2 shadowSlope;
uniform vec3 uProjectionBasis;
uniform vec4 uWorldOrigin;
uniform float hologramTime;
out vec3 normal;
out vec3 localPosition;
out vec3 modelPosition;
out vec3 orientedPosition;
out vec3 fragIsoPos;
out vec4 tint;
out vec4 finish;
out float surface;
out float coverage;
out float holographic;
out vec2 meshUv;
out float hasAuthoredUv;
flat out int materialLayer;
vec3 decodeOctNormal(vec2 e) {
    vec3 v = vec3(e.xy, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0) {
        v.xy = (1.0 - abs(v.yx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
    }
    return normalize(v);
}
mat3 rotation(vec3 a) {
    float c = cos(a.x), s = sin(a.x), p = cos(a.y), q = sin(a.y), r = cos(a.z), t = sin(a.z);
    return mat3(c, s, 0., -s, c, 0., 0., 0., 1.) *
           mat3(p, 0., -q, 0., 1., 0., q, 0., p) *
           mat3(1., 0., 0., 0., r, t, 0., -t, r);
}
void main() {
    int j = int(vertexInfo.y + 0.5);
    mat3 rotate = rotation(instanceRotation.xyz);
    vec3 pos = vertexPosition;
    vec3 nrm = decodeOctNormal(vertexOctNormal);
    if (useBones != 0) {
        mat4 skin = bones[min(71, int(vertexJoints.x + 0.5))] * vertexWeights.x;
        if (vertexWeights.y > 0.0) skin += bones[min(71, int(vertexJoints.y + 0.5))] * vertexWeights.y;
        if (vertexWeights.z > 0.0) skin += bones[min(71, int(vertexJoints.z + 0.5))] * vertexWeights.z;
        if (vertexWeights.w > 0.0) skin += bones[min(71, int(vertexJoints.w + 0.5))] * vertexWeights.w;
        pos = (skin * vec4(vertexPosition, 1.0)).xyz;
        nrm = mat3(skin) * nrm;
    }
    modelPosition = pos * instanceScale.xyz;
    orientedPosition = rotate * modelPosition;
    vec3 p = orientedPosition + instanceTranslation.xyz;
    vec3 safeScale = mix(instanceScale.xyz, vec3(1.0), lessThan(abs(instanceScale.xyz), vec3(1e-5)));
    normal = normalize(rotate * (nrm / safeScale));
    localPosition = p;
    surface = vertexInfo.z;
    meshUv = vertexUv;
    int uvFlags = int(vertexInfo.w + 0.5);
    hasAuthoredUv = float(uvFlags & 1);
    materialLayer = (uvFlags >> 1) - 1;
    tint = vertexColor;
    if (vertexInfo.x > 2.5) tint *= instanceEmission;
    else if (vertexInfo.x > 1.5) tint *= instanceAccent;
    else if (vertexInfo.x > 0.5) tint *= instanceBody;
    else tint.a *= instanceBody.a;
    finish = instanceFinish;
    coverage = instanceBody.a;
    holographic = instanceAnchor.w;
    if (holographic > 0.5) {
        tint.rgb = mix(tint.rgb, vec3(0.22, 0.72, 1.0), 0.6) * (1.15 + 0.08 * sin(hologramTime));
        tint.a *= 0.64;
        coverage = 0.64;
    }
    if (vertexInfo.x > 2.5) surface = 4.0;
    float vertHeight = p.z;
    if (shadowPass != 0) {
        float ground = instanceTranslation.w;
        p.xy += shadowSlope * max(0.0, p.z - ground);
        p.z = ground;
    }
    vec2 screen;
    float depth;
    if (uProjectionBasis.z > 0.5) {
        // First-person eye-level front-on camera for NPC upper-body close-up dialogue.
        screen = instanceAnchor.xy + vec2(p.x * 52.0, -p.z * 52.0);
        fragIsoPos = vec3(screen.x, screen.y + vertHeight * 44.0, vertHeight);
        depth = instanceAnchor.z + p.y * 52.0;
    } else {
        float isoY = uProjectionBasis.x > 1.0 ? uProjectionBasis.x : 18.0;
        float isoZ = uProjectionBasis.y > 1.0 ? uProjectionBasis.y : 44.0;
        screen = instanceAnchor.xy + vec2((p.x - p.y) * 36.0, (p.x + p.y) * isoY - p.z * isoZ);
        fragIsoPos = vec3(screen.x, screen.y + vertHeight * isoZ, vertHeight);
        depth = instanceAnchor.z + (p.x + p.y) * 36.0 + p.z * (72.0 * isoY / max(isoZ, 1.0));
    }
    if (shadowPass != 0) {
        screen += shadowJitter;
        depth = -7000.0;
    }
    gl_Position = mvp * vec4(screen, depth, 1.0);
    int visFlags = int(floor(instanceScale.w + 0.5));
    bool hiddenSlot = (j == 2 && (visFlags & 2) != 0) ||
                      (j == 3 && (visFlags & 4) != 0) ||
                      (j == 4 && (visFlags & 8) != 0);
    if (((imported != 0 ? j == 1 : j == 10) && armed == 0) || hiddenSlot || (shadowPass != 0 && finish.w < 0.5)) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    }
}
)GLSL";

const char *kSoftShadowFragmentBody = R"GLSL(
uniform sampler2D image;
uniform vec2 texel;
uniform vec3 uShadowTint;
in vec2 uv;
out vec4 fragColor;
void main() {
    float a = texture(image, uv).a * 0.20;
    vec2 d1 = texel * 1.25;
    a += (texture(image, uv + vec2(d1.x, 0.0)).a + texture(image, uv - vec2(d1.x, 0.0)).a +
          texture(image, uv + vec2(0.0, d1.y)).a + texture(image, uv - vec2(0.0, d1.y)).a) * 0.095;
    vec2 d2 = texel * 1.65;
    a += (texture(image, uv + vec2( d2.x,  d2.y)).a + texture(image, uv + vec2(-d2.x,  d2.y)).a +
          texture(image, uv + vec2( d2.x, -d2.y)).a + texture(image, uv + vec2(-d2.x, -d2.y)).a) * 0.065;
    vec2 d3 = texel * 2.85;
    a += (texture(image, uv + vec2(d3.x, 0.0)).a + texture(image, uv - vec2(d3.x, 0.0)).a +
          texture(image, uv + vec2(0.0, d3.y)).a + texture(image, uv - vec2(0.0, d3.y)).a) * 0.04;
    fragColor = vec4(uShadowTint, clamp(a, 0.0, 0.62));
}
)GLSL";

const char *kMeshFragmentBodyA = R"GLSL(
uniform int cartoon;
uniform int shadowPass;
uniform float hologramTime;
uniform sampler2DArray pbrBaseArray;
uniform sampler2DArray pbrNormalArray;
uniform sampler2DArray pbrOrmArray;
uniform sampler2DArray pbrDetailBaseArray;
uniform sampler2DArray pbrDetailNormalArray;
uniform sampler2DArray pbrDetailOrmArray;
uniform sampler2DArray assetAlbedoArray;
uniform sampler2DArray assetNormalArray;
uniform sampler2DArray assetOrmArray;
uniform sampler2D damageMask;
uniform int hasPbr;
uniform int hasPbrDetail;
uniform int hasAssetAlbedo;
uniform int hasDamageMask;
uniform vec3 uKeyDir;
uniform vec4 uKeyColor;
uniform vec4 uSkyColor;
uniform vec4 uGroundColor;
uniform vec4 uRimColor;
uniform int uPointLightCount;
uniform vec4 uPointLightPos[16];
uniform vec4 uPointLightColor[16];
uniform vec3 uProjectionBasis;
uniform vec4 uWorldOrigin;
in vec3 normal;
in vec3 localPosition;
in vec3 modelPosition;
in vec3 orientedPosition;
in vec3 fragIsoPos;
in vec4 tint;
in vec4 finish;
in float surface;
in float coverage;
in float holographic;
in vec2 meshUv;
in float hasAuthoredUv;
flat in int materialLayer;
out vec4 fragColor;
vec3 srgbToLinear(vec3 c) {
    return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);
}
vec3 linearToSrgb(vec3 c) {
    c = max(c, vec3(0.0));
    return pow(c, vec3(1.0 / 2.2));
}
float ggxD(float ndh, float a2) {
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (3.14159265 * d * d + 0.0001);
}
float smithV(float ndv, float ndl, float a2) {
    float gv = ndl * sqrt(ndv * ndv * (1.0 - a2) + a2);
    float gl = ndv * sqrt(ndl * ndl * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 0.0005);
}
vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    float t = clamp(1.0 - cosTheta, 0.0, 1.0);
    float t2 = t * t;
    return f0 + (1.0 - f0) * (t2 * t2 * t);
}
vec3 evalDirectPbr(vec3 n, vec3 v, vec3 l, vec3 albedo, vec3 f0, float rough, float metal,
                   vec3 lightRad, float surfType, bool celMode) {
    float rawNdl = dot(n, l);
    float ndl = max(rawNdl, 0.0);
    float ndv = max(dot(n, v), 0.02);
    // Soft wrap lighting for skin so faces/hands stay warm across the terminator.
    bool isSkin = surfType > 6.5 && surfType < 7.5;
    bool isCloth = surfType > 0.5 && surfType < 1.5;
    float wrapNdl = isSkin ? clamp((rawNdl + 0.24) / 1.24, 0.0, 1.0) : ndl;
    float diffFactor = wrapNdl;
    if (celMode) {
        // Anti-aliased 3-band stylized PBR response without stair-stepping on curved cloth folds.
        float band1 = smoothstep(0.14, 0.24, wrapNdl);
        float band2 = smoothstep(0.56, 0.68, wrapNdl);
        diffFactor = mix(0.06, 0.58, band1) + 0.42 * band2;
    }
    vec3 h = normalize(l + v);
    float ndh = max(dot(n, h), 0.0);
    float vdh = max(dot(v, h), 0.0);
    float a = max(rough * rough, 0.045);
    float a2 = a * a;
    vec3 F = fresnelSchlick(vdh, f0);
    float D = ggxD(ndh, a2);
    float V = smithV(ndv, max(ndl, 0.02), a2);
    vec3 spec = D * V * F * ndl;
    if (celMode) {
        spec *= mix(0.72, 1.15, smoothstep(0.25, 0.70, ndh));
    }
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    vec3 diff = (kD * albedo / 3.14159265) * diffFactor;
    // Subsurface scatter warmth on skin terminator + subtle grazing cloth sheen on fabric folds.
    vec3 extra = vec3(0.0);
    if (isSkin) {
        float sss = smoothstep(-0.20, 0.28, rawNdl) * (1.0 - smoothstep(0.18, 0.68, rawNdl));
        extra += albedo * vec3(0.45, 0.14, 0.08) * sss * 0.22;
    } else if (isCloth) {
        float sheen = pow(1.0 - ndv, 3.0) * (0.35 + 0.65 * diffFactor);
        extra += mix(albedo, vec3(1.0), 0.35) * sheen * 0.11;
    }
    return (diff * 3.14159265 + spec + extra) * lightRad;
}
void main() {
    if (shadowPass != 0) {
        fragColor = vec4(0.0, 0.0, 0.0, uGroundColor.w * tint.a);
        return;
    }
    // Stable ordered coverage preserves depth for the player, regardless of batch order.
    // Smooth Z-above fade (coverage in 0.0..0.99) uses screen-door Bayer dithering with opaque output alpha
    // so there is no double-fading or depth-write alpha-sorting corruption during transitions.
    float depthCoverage = coverage < 0.99 ? min(coverage, tint.a) : coverage;
    if (depthCoverage < 0.99) {
        vec2 cell = mod(floor(gl_FragCoord.xy), 4.0);
        float rank = mod(cell.x, 2.0) * 8.0 + mod(cell.y, 2.0) * 12.0;
        rank = mod(rank, 16.0) + mod(floor(cell.x / 2.0) * 2.0 + floor(cell.y / 2.0) * 3.0, 4.0);
        rank = mod(rank, 16.0);
        if ((rank + 0.5) / 16.0 > depthCoverage) discard;
    }
    if (holographic > 0.5) {
        fragColor = vec4(tint.rgb, 1.0);
        return;
    }
    vec3 n = normalize(normal);
    if (gl_FrontFacing && surface > 0.5 && surface < 1.5) {
        n = -n;
    }
    float rough = finish.x;
    float metal = finish.y;
    if (surface > 0.5 && surface < 1.5) { rough = 0.90; metal = 0.0; }
    if (surface > 1.5 && surface < 2.5) {
        // Preserve automotive/aerospace metallic finish for vehicles & aircraft instead of clamping to brushed steel.
        rough = finish.y > 0.45 ? clamp(finish.x, 0.22, 0.46) : 0.44;
        metal = finish.y > 0.45 ? clamp(finish.y, 0.45, 0.78) : 0.36;
    }
    if (surface > 2.5 && surface < 3.5) { rough = 0.12; metal = 0.16; }
    if (surface > 4.5 && surface < 5.5) { rough = 0.92; metal = 0.0; }
    if (surface > 5.5 && surface < 6.5) { rough = 0.86; metal = 0.0; }
    if (surface > 6.5 && surface < 7.5) { rough = 0.66; metal = 0.0; }
    if ((surface > 7.5 && surface < 12.5) || surface > 13.5) { rough = 0.88; metal = 0.0; }
    if (surface > 12.5 && surface < 13.5) { rough = 0.08; metal = 0.22; } // Aerospace / vehicle CanopyGlass
    vec3 baseColor = tint.rgb;
    float ao = 1.0;
    vec3 triW = pow(abs(n), vec3(4.0));
    triW /= max(triW.x + triW.y + triW.z, 1.e-4);
    vec2 triUv = (abs(n.z) > 0.72) ? localPosition.xy : ((abs(n.x) > abs(n.y)) ? localPosition.yz : localPosition.xz);
    triUv *= 0.45;
    vec2 modelTriUv = (abs(n.z) > 0.72) ? modelPosition.xy : ((abs(n.x) > abs(n.y)) ? modelPosition.yz : modelPosition.xz);
    modelTriUv *= 0.45;
    vec2 sampleUv = hasAuthoredUv > 0.5 ? meshUv : triUv;
    bool useAssetAlbedo = hasAssetAlbedo != 0 && materialLayer >= 0;
    vec2 dUvX = dFdx(meshUv), dUvY = dFdy(meshUv);
    // Keep the normal-map basis stable when the world origin is rebased.
    vec3 dPosX = dFdx(orientedPosition), dPosY = dFdy(orientedPosition);
    if (useAssetAlbedo) {
        float uvFreq = max(length(dUvX), length(dUvY));
        float moireFade = smoothstep(0.05, 0.22, uvFreq);
        vec4 texel = texture(assetAlbedoArray, vec3(meshUv, float(materialLayer)));
        // Soften extreme high-frequency grating/signage tiling moire at steep angles or distance.
        vec3 avgTex = mix(texel.rgb, vec3(dot(texel.rgb, vec3(0.299, 0.587, 0.114))), moireFade * 0.45);
        baseColor = mix(texel.rgb, avgTex, moireFade * 0.65) * tint.rgb;
        vec4 assetOrm = texture(assetOrmArray, vec3(meshUv, float(materialLayer)));
        if (assetOrm.a > 0.5) {
            ao *= mix(assetOrm.r, 1.0, moireFade * 0.35);
            rough = clamp(mix(assetOrm.g, 0.62, moireFade * 0.30), 0.05, 1.0);
            metal = assetOrm.b;
        }
        vec3 assetN = texture(assetNormalArray, vec3(meshUv, float(materialLayer))).xyz * 2.0 - 1.0;
        assetN.xy *= (1.0 - moireFade * 0.65);
        float det = dUvX.x * dUvY.y - dUvX.y * dUvY.x;
        if (abs(det) > 1.e-9) {
            vec3 tangent = (dPosX * dUvY.y - dPosY * dUvX.y) / det;
            vec3 bitangent = (dPosY * dUvX.x - dPosX * dUvY.x) / det;
            tangent -= n * dot(n, tangent);
            bitangent -= n * dot(n, bitangent);
            if (length(tangent) > 1.e-6 && length(bitangent) > 1.e-6)
                n = normalize(normalize(tangent) * assetN.x + normalize(bitangent) * assetN.y + n * assetN.z);
        }
    }
    bool isWater = surface > 18.5;
    bool isCanopyGlass = surface > 12.5 && surface < 13.5;
    bool isTerrainPbr = !useAssetAlbedo && !isWater && ((surface > 7.5 && surface < 12.5) || surface > 13.5);
    bool useDetail = !useAssetAlbedo && !isWater && hasPbrDetail != 0 && ((surface > 4.5 && surface < 12.5) || surface > 13.5);
    bool usePilot = !useAssetAlbedo && !isWater && hasPbr != 0 && !useDetail && !isCanopyGlass && (surface < 3.5);
)GLSL";
const char *kMeshFragmentBodyWater = R"GLSL(
    if (isWater) {
        // Dedicated animated planetary ocean shader: multi-octave wave normals, depth absorption,
        // shallow caustics, animated shoreline surf, physical Fresnel sky reflection, and sun sparkle.
        float fragIsoYW = uProjectionBasis.x > 1.0 ? uProjectionBasis.x : 18.0;
        vec2 isoRelW = fragIsoPos.xy - uWorldOrigin.xy;
        vec2 wp = vec2(0.5 * (isoRelW.y / fragIsoYW + isoRelW.x / 36.0),
                       0.5 * (isoRelW.y / fragIsoYW - isoRelW.x / 36.0)) + uWorldOrigin.zw;
        float t = hologramTime;
        float depthM = max(0.0, meshUv.x);
        float shore = clamp(meshUv.y, 0.0, 1.0);
        float w1 = sin(wp.x * 0.62 + wp.y * 0.42 + t * 1.35);
        float w2 = sin(wp.x * -0.48 + wp.y * 0.78 - t * 1.12 + 1.4);
        float w3 = sin((wp.x * 1.35 - wp.y * 1.12) + t * 1.95 + w1 * 0.6);
        float w4 = sin((wp.x * 2.65 + wp.y * 2.15) - t * 2.55 + w2 * 0.5);
        float w5 = cos((wp.x * -3.95 + wp.y * 3.35) + t * 3.15);
        vec3 wn = normalize(vec3(
            (w1 * 0.068 + w3 * 0.052 + w4 * 0.032 + w5 * 0.018),
            (w2 * 0.068 - w3 * 0.044 + w4 * 0.030 - w5 * 0.018),
            1.0));
        vec3 vWater = uProjectionBasis.z > 0.5
            ? vec3(0.0, 1.0, 0.0)
            : normalize(vec3(1.0, 1.0, max(0.35, (uProjectionBasis.y > 1.0 ? uProjectionBasis.y : 44.0) / 52.0)));
        vec3 lWater = normalize(uKeyDir);
        vec3 keyRadW = srgbToLinear(uKeyColor.rgb) * uKeyColor.w;
        vec3 skyLinW = srgbToLinear(uSkyColor.rgb);
        vec3 baseLinW = srgbToLinear(clamp(baseColor, 0.0, 1.0));
        // Rich pelagic-to-turquoise depth absorption & delicate shallow underwater caustics.
        float cA = sin(wp.x * 2.10 + wp.y * 1.45 + t * 1.45 + w2 * 0.85);
        float cB = sin(wp.x * -1.65 + wp.y * 2.35 - t * 1.25 + w1 * 0.75);
        float caustic = pow(clamp(1.0 - abs(cA + cB) * 0.52, 0.0, 1.0), 4.0) * shore * (1.0 - shore * 0.55);
        float waveCrest = clamp((w1 * 0.45 + w2 * 0.35 + w3 * 0.20) * 0.5 + 0.5, 0.0, 1.0);
        vec3 deepWater = baseLinW * mix(0.46, 0.88, waveCrest);
        vec3 shallowGlow = mix(baseLinW * 0.92, vec3(0.06, 0.42, 0.48), 0.42);
        vec3 waterBody = mix(deepWater, shallowGlow, shore * 0.58) + keyRadW * (caustic * 0.14);
        // Diffuse sky/sun subsurface scattering inside the water column.
        float ndlW = max(dot(wn, lWater), 0.0);
        float sss = pow(clamp(dot(vWater, -lWater + wn * 0.65), 0.0, 1.0), 3.0) * (0.35 + 0.65 * shore);
        vec3 litW = waterBody * (skyLinW * (0.56 * uSkyColor.w) + keyRadW * (0.28 + 0.42 * ndlW)) +
                    mix(baseLinW, vec3(0.04, 0.44, 0.48), 0.55) * keyRadW * (sss * 0.32);
        // Physical Schlick Fresnel sky & horizon reflection.
        float ndvW = max(dot(wn, vWater), 0.04);
        float fresnel = 0.025 + 0.975 * pow(1.0 - ndvW, 4.5);
        vec3 reflDirW = reflect(-vWater, wn);
        float horizW = clamp(1.0 - max(reflDirW.z, 0.0), 0.0, 1.0);
        vec3 reflCol = mix(skyLinW * 0.72, mix(skyLinW * 0.98, keyRadW * 0.78, 0.32), horizW * horizW);
        litW = mix(litW, reflCol * max(0.55, uSkyColor.w), clamp(fresnel * 0.68, 0.0, 0.72));
        // Crisp dual-lobe GGX sun specular sparkle dancing on wavelets.
        vec3 hW = normalize(lWater + vWater);
        float ndhW = max(dot(wn, hW), 0.0);
        float specBroad = ggxD(ndhW, 0.022) * smithV(ndvW, max(ndlW, 0.02), 0.022) * 0.036;
        float specGlint = ggxD(ndhW, 0.0018) * smithV(ndvW, max(ndlW, 0.02), 0.0018) * 0.052;
        litW += keyRadW * ((specBroad + specGlint) * max(ndlW, 0.15) * (1.0 - shore * 0.35));
        // Delicate frothy shoreline surf (capped cleanly below bloom threshold) & subtle open-sea flecks.
        float surfNoise = w3 * 0.55 + w4 * 0.35 + w5 * 0.25;
        float surfWave = sin(depthM * 4.2 - t * 2.0 + surfNoise * 2.2);
        float surfRibbon = smoothstep(0.58, 0.94, surfWave) * pow(shore, 2.2) * 0.52;
        float shoreEdge = smoothstep(0.86, 0.995, shore) * (0.58 + 0.28 * clamp(surfNoise * 0.5 + 0.5, 0.0, 1.0));
        float whitecap = smoothstep(0.88, 0.99, (w1 + w2 + w3) * 0.33 + 0.35) * (1.0 - shore) * 0.16;
        float foamAmt = clamp(max(shoreEdge, surfRibbon) + whitecap, 0.0, 0.76);
        vec3 foamCol = vec3(0.58, 0.70, 0.74) * (skyLinW * 0.42 + keyRadW * (0.38 + 0.22 * ndlW));
        litW = mix(litW, min(foamCol, vec3(0.72)), foamAmt);
        // Dynamic 3D point-light reflections on water (coastal beacons, dock lamps, vehicle headlights).
        for (int i = 0; i < 16; ++i) {
            if (i >= uPointLightCount) break;
            vec4 lp = uPointLightPos[i];
            vec2 ds = lp.xy - fragIsoPos.xy;
            vec3 toLight = vec3(0.5 * (ds.y / fragIsoYW + ds.x / 36.0),
                                0.5 * (ds.y / fragIsoYW - ds.x / 36.0),
                                lp.z - fragIsoPos.z);
            float d2 = dot(toLight, toLight);
            float r2 = lp.w * lp.w;
            if (d2 >= r2) continue;
            float dist = sqrt(max(d2, 0.0004));
            float ratio2 = d2 / max(r2, 0.0004);
            float win = clamp(1.0 - ratio2 * ratio2, 0.0, 1.0);
            float atten = (win * win) / (1.0 + d2 * 0.45);
            vec4 lc = uPointLightColor[i];
            vec3 pRad = srgbToLinear(lc.rgb) * (lc.w * atten * 2.4);
            litW += evalDirectPbr(wn, vWater, toLight / dist, waterBody, vec3(0.04), 0.14, 0.0, pRad, 0.0, false);
        }
        fragColor = vec4(linearToSrgb(litW), coverage < 0.99 ? 1.0 : tint.a);
        return;
    }
    if (isCanopyGlass) {
        // Sleek tinted aerospace/vehicle canopy glass with Fresnel sheen (no 2x2 skyscraper window mullions).
        vec3 vCanopy = normalize(vec3(1.0, 1.0, 0.818));
        float ndvC = clamp(dot(n, vCanopy), 0.0, 1.0);
        float rimC = pow(1.0 - ndvC, 3.0);
        baseColor = mix(baseColor * 0.42, vec3(0.46, 0.78, 0.94), rimC * 0.65);
        if (!useAssetAlbedo) {
            rough = 0.08;
            metal = 0.24;
        }
    } else if (useDetail || usePilot) {
        vec3 pbrBase = vec3(1.0);
        vec3 pbrNrm = vec3(0.0, 0.0, 1.0);
        vec3 pbrOrm = vec3(1.0, rough, metal);
        float normalStrength = 0.34;
        float grainStrength = 0.24;
        float aoStrength = 0.38;
        bool isGlassPbr = (surface > 2.5 && surface < 3.5);
        bool useSmoothTriplanar = isTerrainPbr || (surface > 5.5 && surface < 6.5);
        if (useDetail) {
            // Detail 512^2 array: 0=SkinMicrograin, 1=Habitat_Concrete, 3=Road_Basalt, 4=Rock_Surface_v4,
            // 6=Terrain_AlienGrass, 7=Terrain_Dunes, 8=Terrain_Regolith,
            // 9=Terrain_CoastalSand_v4, 10=Terrain_Forest, 11=Terrain_SoilDirt_v4,
            // 12=Terrain_SnowIce_v4, 13=Terrain_CliffBasalt_v4.
            float detailLayer = 3.0;
            float triScale = 0.32;
            if (surface > 17.5) { detailLayer = 13.0; triScale = 0.24; normalStrength = 0.56; grainStrength = 0.44; aoStrength = 0.54; }
            else if (surface > 16.5) { detailLayer = 12.0; triScale = 0.16; normalStrength = 0.34; grainStrength = 0.28; aoStrength = 0.36; }
            else if (surface > 15.5) { detailLayer = 11.0; triScale = 0.22; normalStrength = 0.44; grainStrength = 0.36; aoStrength = 0.46; }
            else if (surface > 14.5) { detailLayer = 10.0; triScale = 0.18; normalStrength = 0.42; grainStrength = 0.36; aoStrength = 0.48; }
            else if (surface > 13.5) { detailLayer = 9.0; triScale = 0.17; normalStrength = 0.36; grainStrength = 0.30; aoStrength = 0.36; }
            else if (surface > 11.5) { detailLayer = 1.0; triScale = 0.28; normalStrength = 0.34; grainStrength = 0.26; aoStrength = 0.44; }
            else if (surface > 10.5) { detailLayer = 3.0; triScale = 0.34; normalStrength = 0.34; grainStrength = 0.28; aoStrength = 0.42; }
            else if (surface > 9.5) { detailLayer = 8.0; triScale = 0.20; normalStrength = 0.46; grainStrength = 0.36; aoStrength = 0.46; }
            else if (surface > 8.5) { detailLayer = 7.0; triScale = 0.17; normalStrength = 0.40; grainStrength = 0.34; aoStrength = 0.42; }
            else if (surface > 7.5) { detailLayer = 6.0; triScale = 0.18; normalStrength = 0.40; grainStrength = 0.34; aoStrength = 0.44; }
            else if (surface > 6.5) { detailLayer = 0.0; normalStrength = 0.20; grainStrength = 0.14; aoStrength = 0.24; }
            else if (surface > 5.5) { detailLayer = 4.0; triScale = 0.36; normalStrength = 0.50; grainStrength = 0.42; aoStrength = 0.52; }
            if (useSmoothTriplanar) {
                vec3 tp = isTerrainPbr ? localPosition : modelPosition;
                vec2 uvXY = tp.xy * triScale;
                vec2 uvYZ = tp.yz * triScale;
                vec2 uvXZ = tp.xz * triScale;
                pbrBase = texture(pbrDetailBaseArray, vec3(uvXY, detailLayer)).rgb * triW.z +
                          texture(pbrDetailBaseArray, vec3(uvYZ, detailLayer)).rgb * triW.x +
                          texture(pbrDetailBaseArray, vec3(uvXZ, detailLayer)).rgb * triW.y;
                pbrNrm = (texture(pbrDetailNormalArray, vec3(uvXY, detailLayer)).xyz * triW.z +
                          texture(pbrDetailNormalArray, vec3(uvYZ, detailLayer)).xyz * triW.x +
                          texture(pbrDetailNormalArray, vec3(uvXZ, detailLayer)).xyz * triW.y) * 2.0 - 1.0;
                pbrOrm = texture(pbrDetailOrmArray, vec3(uvXY, detailLayer)).rgb * triW.z +
                         texture(pbrDetailOrmArray, vec3(uvYZ, detailLayer)).rgb * triW.x +
                         texture(pbrDetailOrmArray, vec3(uvXZ, detailLayer)).rgb * triW.y;
                // Smooth terrain-painted unpaved rural road splat (no floating road mesh!):
                // abs(meshUv.x) = feathered road mask [0..1] (sign < 0 => gravel, > 0 => dirt),
                // meshUv.y = continuous normalized lateral distance from road centerline (bestDist / halfW).
                if (isTerrainPbr && hasAuthoredUv < 0.5 && abs(meshUv.x) > 0.004) {
                    float rb = smoothstep(0.0, 1.0, clamp(abs(meshUv.x), 0.0, 1.0));
                    bool isGravelRoad = meshUv.x < 0.0;
                    float roadLayer = isGravelRoad ? 8.0 : 11.0; // 11=Terrain_SoilDirt_v4, 8=Terrain_Regolith
                    float roadScale = isGravelRoad ? 0.24 : 0.28;
                    vec2 rXY = tp.xy * roadScale;
                    vec2 rYZ = tp.yz * roadScale;
                    vec2 rXZ = tp.xz * roadScale;
                    vec3 rBase = texture(pbrDetailBaseArray, vec3(rXY, roadLayer)).rgb * triW.z +
                                 texture(pbrDetailBaseArray, vec3(rYZ, roadLayer)).rgb * triW.x +
                                 texture(pbrDetailBaseArray, vec3(rXZ, roadLayer)).rgb * triW.y;
                    vec3 rNrm = (texture(pbrDetailNormalArray, vec3(rXY, roadLayer)).xyz * triW.z +
                                 texture(pbrDetailNormalArray, vec3(rYZ, roadLayer)).xyz * triW.x +
                                 texture(pbrDetailNormalArray, vec3(rXZ, roadLayer)).xyz * triW.y) * 2.0 - 1.0;
                    vec3 rOrm = texture(pbrDetailOrmArray, vec3(rXY, roadLayer)).rgb * triW.z +
                                texture(pbrDetailOrmArray, vec3(rYZ, roadLayer)).rgb * triW.x +
                                texture(pbrDetailOrmArray, vec3(rXZ, roadLayer)).rgb * triW.y;
                    // Per-pixel twin wheel-track ruts (zero diagonal vertex aliasing or endpoint U-loops).
                    float latR = clamp(meshUv.y, 0.0, 2.5);
                    float rutOff = latR - 0.44;
                    float rut = exp(-(rutOff * rutOff) / 0.048) * rb * smoothstep(0.40, 0.88, rb);
                    baseColor *= (1.0 - rut * 0.13);
                    pbrBase = mix(pbrBase, rBase, rb);
                    pbrNrm = normalize(mix(pbrNrm, rNrm, rb));
                    pbrOrm = mix(pbrOrm, rOrm, rb);
                    normalStrength = mix(normalStrength, 0.36, rb);
                    grainStrength = mix(grainStrength, 0.34, rb);
                }
            } else {
                vec2 dUv = (surface > 6.5 && surface < 7.5) ? sampleUv * 1.8 : sampleUv;
                pbrBase = texture(pbrDetailBaseArray, vec3(dUv, detailLayer)).rgb;
                pbrNrm = texture(pbrDetailNormalArray, vec3(dUv, detailLayer)).xyz * 2.0 - 1.0;
                pbrOrm = texture(pbrDetailOrmArray, vec3(dUv, detailLayer)).rgb;
            }
        } else {
            // Pilot 1024^2 array: 0=CastPaving, 1=TechnicalWeave(Fabric), 2=BrushedSteel(Metal),
            // 3=PaintedAlloy(Vehicles/Aircraft), 4=Colony_GlassCurtain(Glass/Windows/Domes).
            float layer = isGlassPbr ? 4.0
                        : (surface > 0.5 && surface < 1.5) ? 1.0
                        : (surface > 1.5 && surface < 2.5) ? (metal > 0.45 ? 3.0 : 2.0)
                        : (metal > 0.35 ? 3.0 : 0.0);
            pbrBase = texture(pbrBaseArray, vec3(sampleUv, layer)).rgb;
            pbrNrm = texture(pbrNormalArray, vec3(sampleUv, layer)).xyz * 2.0 - 1.0;
            pbrOrm = texture(pbrOrmArray, vec3(sampleUv, layer)).rgb;
            if (isGlassPbr) {
                normalStrength = 0.52;
                aoStrength = 0.52;
            } else if (layer > 2.5 && layer < 3.5) {
                // Smooth automotive/aerospace painted alloy finish without harsh panel streaks.
                normalStrength = 0.16;
                grainStrength = 0.12;
                aoStrength = 0.22;
            }
        }
        vec3 tangent;
        vec3 bitangent;
        float uvDet = dUvX.x * dUvY.y - dUvX.y * dUvY.x;
)GLSL";
const char *kMeshFragmentBodyB = R"GLSL(
        if (hasAuthoredUv > 0.5 && !useSmoothTriplanar && abs(uvDet) > 1.e-9) {
            tangent = (dPosX * dUvY.y - dPosY * dUvX.y) / uvDet;
            bitangent = (dPosY * dUvX.x - dPosX * dUvY.x) / uvDet;
            tangent -= n * dot(n, tangent);
            bitangent -= n * dot(n, bitangent);
            if (length(tangent) > 1.e-6 && length(bitangent) > 1.e-6) {
                tangent = normalize(tangent);
                bitangent = normalize(bitangent);
            } else {
                vec3 upRef = abs(n.z) > 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
                tangent = normalize(cross(upRef, n));
                bitangent = cross(n, tangent);
            }
        } else {
            vec3 upRef = abs(n.z) > 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
            tangent = normalize(cross(upRef, n));
            bitangent = cross(n, tangent);
        }
        vec3 detailN = normalize(tangent * pbrNrm.x + bitangent * pbrNrm.y + n * max(0.25, pbrNrm.z));
        n = normalize(mix(n, detailN, normalStrength));
        if (isGlassPbr) {
            vec3 tintedGlass = pbrBase * mix(vec3(1.0), baseColor * 1.45, 0.60);
            baseColor = mix(baseColor, tintedGlass, 0.90);
            ao = mix(1.0, pbrOrm.r, aoStrength);
            rough = clamp(mix(0.14, pbrOrm.g, 0.60), 0.08, 0.72);
            metal = clamp(mix(0.18, pbrOrm.b, 0.45), 0.0, 0.85);
        } else {
            float grain = dot(pbrBase, vec3(0.299, 0.587, 0.114));
            baseColor *= mix(1.0, clamp(0.74 + grain * 0.52, 0.74, 1.24), grainStrength);
            if (isTerrainPbr) {
                // Smooth world-locked dual-scale organic macro variation (100% seamless across terrain chunks).
                float fragIsoYT = uProjectionBasis.x > 1.0 ? uProjectionBasis.x : 18.0;
                vec2 isoRelT = fragIsoPos.xy - uWorldOrigin.xy;
                vec2 wt = vec2(0.5 * (isoRelT.y / fragIsoYT + isoRelT.x / 36.0),
                               0.5 * (isoRelT.y / fragIsoYT - isoRelT.x / 36.0)) + uWorldOrigin.zw;
                float mA = sin(wt.x * 0.055 + wt.y * 0.041) * cos(wt.y * 0.063 - wt.x * 0.033);
                float mB = sin(wt.x * 0.185 - wt.y * 0.142 + mA * 1.4);
                float macro = mA * 0.048 + mB * 0.026;
                baseColor *= vec3(1.0 + macro, 1.0 + macro * 0.85, 1.0 - macro * 0.55);
            }
            ao = mix(1.0, pbrOrm.r, aoStrength);
            rough = clamp(mix(rough, pbrOrm.g, isTerrainPbr ? 0.48 : 0.35), 0.08, 0.98);
            if (surface > 13.5 && surface < 14.5) {
                // Moist coastal sand glistens gently under the sky.
                rough = min(rough, 0.42);
            } else if (surface > 16.5 && surface < 17.5) {
                // Frosted alpine snow & glacial ice catches crisp sunlight highlights.
                rough = min(rough, 0.34);
            } else if (surface > 10.5 && surface < 11.5) {
                // Sleek urban asphalt catches subtle streetlight & neon reflections.
                rough = min(rough, 0.48);
                metal = max(metal, 0.08);
            }
            metal = clamp(mix(metal, pbrOrm.b, 0.25), 0.0, 1.0);
        }
    }
    float damage = clamp(abs(finish.w) - 1.0, 0.0, 1.0);
    if (hasDamageMask != 0 && damage > 0.01 && surface < 2.5) {
        vec3 dmg = texture(damageMask, modelTriUv * 1.45).rgb;
        float chips = smoothstep(0.30, 0.78, dmg.r) * damage;
        float soot = smoothstep(0.22, 0.72, dmg.g) * damage;
        float scuffs = smoothstep(0.25, 0.75, dmg.b) * damage;
        baseColor = mix(baseColor, vec3(0.46, 0.49, 0.54), chips * 0.75);
        baseColor = mix(baseColor, vec3(0.06, 0.06, 0.07), soot * 0.80);
        rough = clamp(rough + scuffs * 0.35 + soot * 0.25 - chips * 0.15, 0.08, 0.98);
        metal = clamp(metal + chips * 0.45 - soot * 0.45, 0.0, 1.0);
    }
    if (surface > 3.5 && surface < 4.5) {
        float emBoost = finish.z > 0.0 ? finish.z : 1.0;
        vec3 emissive = (useAssetAlbedo ? baseColor : tint.rgb) * (1.28 + emBoost * 0.62);
        fragColor = vec4(emissive, coverage < 0.99 ? 1.0 : tint.a);
        return;
    }
    vec3 albedo = srgbToLinear(clamp(baseColor, 0.0, 1.0));
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    vec3 v = uProjectionBasis.z > 0.5
        ? vec3(0.0, 1.0, 0.0)
        : normalize(vec3(1.0, 1.0, max(0.35, (uProjectionBasis.y > 1.0 ? uProjectionBasis.y : 44.0) / 52.0)));
    vec3 l = normalize(uKeyDir);
    bool celMode = cartoon != 0;

    // 1) Primary directional sun/key light + subtle cool sky fill from opposite azimuth (prevents crushed shadows).
    vec3 keyRad = srgbToLinear(uKeyColor.rgb) * uKeyColor.w;
    vec3 lit = evalDirectPbr(n, v, l, albedo, f0, rough, metal, keyRad, surface, celMode) * mix(0.72, 1.0, ao);
    vec3 fillDir = normalize(vec3(-l.x, -l.y, 0.58));
    vec3 skyLin = srgbToLinear(uSkyColor.rgb);
    vec3 groundLin = srgbToLinear(uGroundColor.rgb);
    float fillNdl = max(dot(n, fillDir), 0.0);
    lit += albedo * (1.0 - metal * 0.55) * skyLin * (fillNdl * 0.24 * uSkyColor.w) * ao;

    // 2) Hemisphere sky/ground diffuse IBL + environment specular reflection (gives shadow sides rich color volume).
    float hemi = clamp(n.z * 0.5 + 0.5, 0.0, 1.0);
    float ndv = max(dot(n, v), 0.02);
    vec3 fEnv = fresnelSchlick(ndv, f0) * (1.0 - rough * 0.72);
    vec3 kDEnv = (vec3(1.0) - fEnv) * (1.0 - metal * 0.60);
    vec3 envDiff = mix(groundLin, skyLin, hemi) * uSkyColor.w * albedo * kDEnv * ao;
    vec3 reflDir = reflect(-v, n);
    float reflUp = clamp(reflDir.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 envSpecColor = mix(groundLin * 0.90, skyLin * 1.45, reflUp);
    vec3 envSpec = envSpecColor * fEnv * ((1.0 - rough) * (1.0 - rough) * 0.75 + 0.10) * uSkyColor.w * ao;
    lit += envDiff + envSpec;

    // 3) Subtle atmospheric Fresnel rim light (separates character silhouettes cleanly in isometric view).
    float rimPow = pow(1.0 - ndv, 3.0) * (0.35 + 0.65 * hemi);
    lit += srgbToLinear(uRimColor.rgb) * (uRimColor.w * rimPow) * mix(vec3(0.65), albedo + 0.35, 0.45) * ao;

    // 4) Dynamic 3D point lights in isometric world space (streetlights, lamps, muzzle flash, beacons).
    float fragIsoY = uProjectionBasis.x > 1.0 ? uProjectionBasis.x : 18.0;
    for (int i = 0; i < 16; ++i) {
        if (i >= uPointLightCount) break;
        vec4 lp = uPointLightPos[i];
        vec2 ds = lp.xy - fragIsoPos.xy;
        vec3 toLight = vec3(0.5 * (ds.y / fragIsoY + ds.x / 36.0),
                            0.5 * (ds.y / fragIsoY - ds.x / 36.0),
                            lp.z - fragIsoPos.z);
        float d2 = dot(toLight, toLight);
        float r2 = lp.w * lp.w;
        if (d2 >= r2) continue;
        float dist = sqrt(max(d2, 0.0004));
        float ratio2 = d2 / max(r2, 0.0004);
        float win = clamp(1.0 - ratio2 * ratio2, 0.0, 1.0);
        float atten = (win * win) / (1.0 + d2 * 0.55);
        vec4 lc = uPointLightColor[i];
        vec3 pRad = srgbToLinear(lc.rgb) * (lc.w * atten * 2.1);
        lit += evalDirectPbr(n, v, toLight / dist, albedo, f0, rough, metal, pRad, surface, false);
    }

    vec3 outColor = linearToSrgb(lit);
    fragColor = vec4(outColor, coverage < 0.99 ? 1.0 : tint.a);
}
)GLSL";

const char *kDarkFragmentBody = R"GLSL(
uniform sampler2D occupancy;
uniform sampler2D depthImage;
uniform float viewZoom;
uniform vec2 viewExtent;
uniform float mapSize;
uniform vec2 origin;
uniform vec4 lights[24];
uniform vec4 scanner;
uniform int lightCount;
uniform vec2 aim;
in vec2 uv;
out vec4 fragColor;
float trace(vec2 from, vec2 to) {
    vec2 delta = to - from;
    vec2 cell = floor(from);
    vec2 end = floor(to);
    vec2 stepDir = sign(delta);
    vec2 inverse = 1.0 / max(abs(delta), vec2(0.00001));
    vec2 edge = mix(cell, cell + 1.0, stepDir * 0.5 + 0.5);
    vec2 crossing = abs(edge - from) * inverse;
    for (int i = 0; i < 48; ++i) {
        if (all(equal(cell, end))) return 1.0;
        if (any(lessThan(cell, vec2(0.0))) || any(greaterThanEqual(cell, vec2(mapSize)))) return 0.0;
        if (texture(occupancy, (cell + 0.5) / mapSize).r > 0.5) return 0.0;
        if (crossing.x < crossing.y) { cell.x += stepDir.x; crossing.x += inverse.x; }
        else { cell.y += stepDir.y; crossing.y += inverse.y; }
    }
    return 0.0;
}
void main() {
    vec2 ext = viewExtent.x > 1.0 ? viewExtent : vec2(1280.0, 800.0);
    vec2 screen = vec2(uv.x * ext.x, (1.0 - uv.y) * ext.y);
    vec2 pivot = vec2(ext.x * 0.5, ext.y * 0.57);
    screen = pivot + (screen - pivot) / viewZoom;
    vec2 s = screen - origin;
    float d = texture(depthImage, uv).r;
    float height = d < 0.9999 ? max(0.0, ((0.5 - d) * 131072.0 - 2.0 * s.y) / (88.0 + 1296.0 / 44.0)) : 0.0;
    float sum = (s.y + 44.0 * height) / 18.0;
    float difference = s.x / 36.0;
    vec2 world = vec2(sum + difference, sum - difference) * 0.5;
    float light = 0.0;
    for (int i = 0; i < 24; ++i) {
        if (i >= lightCount) break;
        vec4 source = lights[i];
        float distance = length(world - source.xy);
        if (distance >= source.z) continue;
        float amount = min(1.0, (1.0 - distance / source.z) * 1.8) * source.w;
        if (i == 1) {
            vec2 delta = world - source.xy;
            vec2 direction = vec2(delta.x - delta.y, (delta.x + delta.y) * 0.5);
            float alignment = length(direction) > 0.001 ? dot(normalize(direction), aim) : 1.0;
            amount *= smoothstep(0.86, 0.96, alignment);
        }
        if (amount <= 0.001) continue;
        float visible = (trace(source.xy, world) +
                         trace(source.xy + vec2(0.025, -0.025), world) +
                         trace(source.xy + vec2(-0.025, 0.025), world)) / 3.0;
        light = max(light, amount * visible);
    }
    // The sensor illuminates only its thin floor band; walls and people retain the darkness mask.
    if (scanner.w > 0.0 && height < 0.10) {
        float band = abs(length(world - scanner.xy) - scanner.z) / max(0.05, scanner.z * 0.024);
        light = max(light, (1.0 - smoothstep(0.25, 1.0, band)) * scanner.w);
    }
    fragColor = vec4(0.0, 0.0, 0.0, 1.0 - clamp(light, 0.0, 1.0));
}
)GLSL";

const char *kMaskCompositeFragmentBody = R"GLSL(
uniform sampler2D image;
uniform vec2 texel;
uniform int soften;
in vec2 uv;
out vec4 fragColor;
void main() {
    vec4 value = texture(image, uv);
    if (soften != 0) {
        value *= 0.25;
        value += (texture(image, uv + vec2(texel.x, 0.0)) + texture(image, uv - vec2(texel.x, 0.0)) +
                  texture(image, uv + vec2(0.0, texel.y)) + texture(image, uv - vec2(0.0, texel.y))) * 0.125;
        value += (texture(image, uv + texel) + texture(image, uv - texel) +
                  texture(image, uv + vec2(texel.x, -texel.y)) + texture(image, uv + vec2(-texel.x, texel.y))) * 0.0625;
    }
    fragColor = value;
}
)GLSL";

const char *kEffectVertexBody = R"GLSL(
layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec4 vertexColor;
layout(location = 2) in vec2 vertexUv;
uniform mat4 mvp;
out vec2 uv;
out vec4 tint;
void main() {
    gl_Position = mvp * vec4(vertexPosition, 1.0);
    uv = vertexUv;
    tint = vertexColor;
}
)GLSL";

const char *kEffectFragmentBody = R"GLSL(
uniform float seconds;
uniform int effect;
uniform sampler2D effectMasks;
uniform sampler2D waterFlow;
uniform sampler2D surfaceImage;
uniform int hasEffectTex;
in vec2 uv;
in vec4 tint;
out vec4 fragColor;
void main() {
    if (effect == 4) {
        vec2 tile = uv * vec2(1.6, 3.2);
        vec2 flow = texture(surfaceImage, tile).rg * 2.0 - 1.0;
        float phase = fract(seconds * 0.23);
        float a = texture(surfaceImage, tile - vec2(0.0, phase) + flow * phase * 0.15).b;
        float b = texture(surfaceImage, tile - vec2(0.0, phase - 1.0) + flow * (phase - 1.0) * 0.15).b;
        float foam = smoothstep(0.27, 0.80, mix(a, b, phase));
        float bank = max(1.0 - smoothstep(0.0, 0.23, uv.x), smoothstep(0.77, 1.0, uv.x));
        fragColor = vec4(mix(vec3(.06,.24,.32), vec3(.52,.86,.89), foam), .37 + foam * (.20 + .22 * bank));
    } else if (effect == 5) {
        vec2 tile = uv * vec2(1.8, 1.0) + vec2(seconds * .07, -seconds * .17);
        vec2 flow = texture(surfaceImage, tile).rg * 2.0 - 1.0;
        float veil = texture(surfaceImage, tile + flow * vec2(.17,.22)).a;
        float edge = smoothstep(0.0, .13, uv.y) * (1.0 - smoothstep(.35, 1.0, uv.y));
        float ends = smoothstep(0.0,.07,uv.x) * (1.0 - smoothstep(.93,1.0,uv.x));
        fragColor = vec4(mix(vec3(.25,.07,.43), vec3(.94,.30,.64), veil),
                         smoothstep(.25,.85,veil) * edge * ends * .48);
    } else if (effect == 0) {
        float wave = sin(uv.x * 25.0 + uv.y * 13.0 - seconds * 2.2) * 0.5 + 0.5;
        float ripple = sin(length(uv - 0.5) * 48.0 - seconds * 3.0) * 0.5 + 0.5;
        float foam = pow(wave * ripple, 3.0);
        if (hasEffectTex != 0) {
            vec2 flow = (texture(waterFlow, uv).rg * 2.0 - 1.0) * 0.035;
            vec2 wuv = uv + vec2(0.021, -0.013) * seconds + flow * sin(seconds * 1.4);
            float maskR = texture(effectMasks, wuv).r;
            foam = mix(foam, maskR * (0.65 + 0.35 * wave), 0.65);
        }
        vec3 water = mix(vec3(0.025, 0.13, 0.19), vec3(0.12, 0.52, 0.59), foam);
        fragColor = vec4(water, 0.86);
    } else if (effect == 1) {
        float height = 1.0 - uv.y;
        float sway = sin(height * 12.0 - seconds * 6.0) * 0.09 * height;
        float width = (1.0 - height) * 0.35 + 0.035;
        float flame = 1.0 - smoothstep(width * 0.3, width, abs(uv.x - 0.5 + sway));
        flame *= smoothstep(0.0, 0.08, uv.y) * smoothstep(0.0, 0.1, height);
        if (hasEffectTex != 0) {
            float breakup = texture(effectMasks, vec2(uv.x, uv.y * 2.0) + vec2(0.0, -0.67 * seconds)).g;
            flame *= mix(0.65, 1.25, breakup);
        }
        vec3 color = mix(vec3(1.0, 0.22, 0.035), vec3(1.0, 0.9, 0.3), clamp(flame * (1.0 - height), 0.0, 1.0));
        fragColor = vec4(color, clamp(flame, 0.0, 1.0));
    } else if (effect == 3) {
        float t = uv.x, y = uv.y - 0.5;
        float envelope = smoothstep(0.0, 0.07, t) * pow(max(0.0, 1.0 - t), 1.35);
        float separation = 0.19 * pow(1.0 - t, 1.7);
        float width = 0.045 + 0.045 * sin(t * 3.14159);
        float sway = sin(t * 18.0 - seconds * 17.0) * 0.012 * t;
        float cores = exp(-pow((y - separation + sway) / width, 2.0)) +
                      exp(-pow((y + separation + sway) / width, 2.0));
        float halo = exp(-pow(y / (0.26 * pow(1.0 - t, 0.7) + 0.012), 2.0)) * envelope;
        float alpha = clamp(cores * envelope * 0.93 + halo * 0.37, 0.0, 1.0) * tint.a;
        if (hasEffectTex != 0) {
            float breakup = texture(effectMasks, vec2(uv.y, uv.x * 2.0) + vec2(0.0, -0.67 * seconds)).g;
            alpha *= mix(0.72, 1.15, breakup);
        }
        vec3 outer = mix(vec3(0.035, 0.16, 0.68), tint.rgb, 0.40);
        vec3 inner = mix(tint.rgb, vec3(0.55, 1.0, 1.0), 0.60);
        fragColor = vec4(mix(outer, inner, clamp(cores * envelope, 0.0, 1.0)), clamp(alpha, 0.0, 1.0));
    } else {
        float radius = length((uv - 0.5) * 2.0);
        float ring = 1.0 - smoothstep(0.02, 0.11, abs(radius - 0.78));
        if (hasEffectTex != 0) {
            float scan = texture(effectMasks, uv + vec2(0.0, -0.17 * seconds)).b;
            ring *= mix(0.77, 1.15, scan);
        }
        fragColor = vec4(0.35, 0.93, 1.0, clamp(ring * 0.8, 0.0, 1.0));
    }
}
)GLSL";

bool IsIdentitySkin(const models::SkinMatrices &m, size_t count = models::kMaxSkinBones)
{
    const size_t limit = (std::min)(count, size_t(models::kMaxSkinBones));
    for (size_t j = 0; j < limit; ++j)
    {
        for (size_t r = 0; r < 4; ++r)
        {
            for (size_t c = 0; c < 4; ++c)
            {
                const float expected = r == c ? 1.f : 0.f;
                if (std::fabs(m[j * 16 + c * 4 + r] - expected) > 1.e-5f)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

void Multiply4x4(const float *a, const float *b, float *out)
{
    for (int c = 0; c < 4; ++c)
    {
        const float b0 = b[c * 4 + 0], b1 = b[c * 4 + 1], b2 = b[c * 4 + 2], b3 = b[c * 4 + 3];
        out[c * 4 + 0] = a[0] * b0 + a[4] * b1 + a[8] * b2 + a[12] * b3;
        out[c * 4 + 1] = a[1] * b0 + a[5] * b1 + a[9] * b2 + a[13] * b3;
        out[c * 4 + 2] = a[2] * b0 + a[6] * b1 + a[10] * b2 + a[14] * b3;
        out[c * 4 + 3] = a[3] * b0 + a[7] * b1 + a[11] * b2 + a[15] * b3;
    }
}

models::Point Cross(models::Point a, models::Point b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
models::Point Unit(models::Point p)
{
    float l = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    return l > .000001f ? models::Point{p.x / l, p.y / l, p.z / l} : models::Point{0, 0, 1};
}
} // namespace

namespace rendering
{
struct VertexBuffer
{
    GLuint id = 0;
    GLuint ebo = 0;
    ~VertexBuffer()
    {
        if (id)
        {
            glDeleteBuffers(1, &id);
        }
        if (ebo)
        {
            glDeleteBuffers(1, &ebo);
        }
    }
};
struct Mesh::Data
{
    using Vertex = models::PackedResourceVertex;
    std::shared_ptr<VertexBuffer> buffer;
    std::array<models::SubmeshRange, size_t(models::LodLevel::Count)> lods = {};
    GLenum indexType = GL_UNSIGNED_INT;
    GLint baseVertex = 0;
    bool inMegaBuffer = false;
    bool hasLods = false;
    float boundSpan = 1.f;
    float roughness = .7f, metallic = .2f;
    bool ground = false;
    bool imported = false;
    bool staticResource = false;
    bool identityBindPose = true;
    bool holographic = false;
    unsigned int boneCount = 0;
    models::SkinMatrices bindPose = {};
};
Mesh::Mesh() : data(new Data())
{
}
Mesh::~Mesh() = default;
} // namespace rendering

struct Renderer::MeshData
{
    struct Instance
    {
        // scale.w carries armed flag (1/0); rotation.w carries SSBO bone base index (-1 if unskinned).
        float anchor[4], scale[4], rotation[4], body[4], accent[4], emission[4], finish[4], translation[4];
    };
    struct DrawElementsIndirectCommand
    {
        GLuint count = 0;
        GLuint instanceCount = 0;
        GLuint firstIndex = 0;
        GLint baseVertex = 0;
        GLuint baseInstance = 0;
    };
    static_assert(sizeof(DrawElementsIndirectCommand) == 20, "Indirect command must be 20 bytes");
    struct MegaSlice
    {
        GLint baseVertex = 0;
        std::array<models::SubmeshRange, size_t(models::LodLevel::Count)> lods = {};
    };
    struct Batch
    {
        std::shared_ptr<rendering::Mesh> mesh;
        models::SkinMatrices bones;
        std::uint8_t lod = 0;
        bool armed = false;
        bool posed = false;
        int bindPoseSlot = -1;
        std::vector<Instance> instances;
        size_t instanceOffset = 0;
        size_t baseInstance = 0;
    };
    struct MaterialKey
    {
        models::Palette palette;
        float roughness = 0, metallic = 0;
        unsigned char ground = 0;
        bool operator==(const MaterialKey &o) const
        {
            return ground == o.ground && roughness == o.roughness && metallic == o.metallic &&
                   palette.body == o.palette.body && palette.accent == o.palette.accent &&
                   palette.emission == o.palette.emission;
        }
    };
    struct MaterialKeyHash
    {
        size_t operator()(const MaterialKey &k) const noexcept
        {
            // Hash fields explicitly to avoid uninitialized struct padding bytes thrashing the material cache.
            size_t h = 1469598103934665603ULL;
            auto mix = [&](const void *ptr, size_t n) {
                const auto *bytes = static_cast<const unsigned char *>(ptr);
                for (size_t i = 0; i < n; ++i)
                {
                    h ^= bytes[i];
                    h *= 1099511628211ULL;
                }
            };
            mix(k.palette.body.data(), sizeof(k.palette.body));
            mix(k.palette.accent.data(), sizeof(k.palette.accent));
            mix(k.palette.emission.data(), sizeof(k.palette.emission));
            mix(&k.roughness, sizeof(k.roughness));
            mix(&k.metallic, sizeof(k.metallic));
            mix(&k.ground, sizeof(k.ground));
            return h;
        }
    };
    std::unordered_map<const models::Model *, std::shared_ptr<rendering::Mesh>> meshes;
    // Dynamic RegisterStatic assemblies share one immutable GPU VBO+EBO across wrappers.
    std::unordered_map<unsigned int, std::weak_ptr<rendering::VertexBuffer>> resourceBuffers;
    // Global Mega-VBO + Mega-EBO for all immutable v4 pack assets (zero VBO/EBO rebinds + MDI).
    std::shared_ptr<rendering::VertexBuffer> megaBuffer;
    std::vector<MegaSlice> megaSlices;
    std::vector<DrawElementsIndirectCommand> indirectCommands;
    GLuint indirectBuffer = 0;
    size_t indirectCapacity = 0;
    void EnsureMegaBuffer()
    {
        if (megaBuffer)
        {
            return;
        }
        const size_t packCount = models::ResourceAssets::SharedMeshCount();
        if (packCount == 0)
        {
            return;
        }
        size_t totalVerts = 0, totalIndices = 0;
        for (size_t id = 1; id <= packCount; ++id)
        {
            const auto &res = models::ResourceAssets::Get(unsigned(id));
            if (res.IsRosterPart()) continue;
            totalVerts += res.packedVertices.size();
            totalIndices += res.indexBytes == 2 ? res.indices16.size() : res.indices32.size();
        }
        std::vector<models::PackedResourceVertex> verts;
        std::vector<std::uint32_t> indices;
        verts.reserve(totalVerts);
        indices.reserve(totalIndices);
        megaSlices.assign(packCount + 1, {});
        for (size_t id = 1; id <= packCount; ++id)
        {
            const auto &res = models::ResourceAssets::Get(unsigned(id));
            if (res.IsRosterPart()) continue;
            auto &slice = megaSlices[id];
            slice.baseVertex = GLint(verts.size());
            const std::uint32_t baseIndex = std::uint32_t(indices.size());
            for (size_t k = 0; k < size_t(models::LodLevel::Count); ++k)
            {
                slice.lods[k] = {baseIndex + res.lods[k].firstIndex, res.lods[k].indexCount};
            }
            verts.insert(verts.end(), res.packedVertices.begin(), res.packedVertices.end());
            if (res.indexBytes == 2)
            {
                for (std::uint16_t idx : res.indices16)
                {
                    indices.push_back(std::uint32_t(idx));
                }
            }
            else
            {
                indices.insert(indices.end(), res.indices32.begin(), res.indices32.end());
            }
        }
        megaBuffer = std::make_shared<rendering::VertexBuffer>();
        glBindVertexArray(0);
        glGenBuffers(1, &megaBuffer->id);
        glBindBuffer(GL_ARRAY_BUFFER, megaBuffer->id);
        const size_t vBytes = verts.size() * sizeof(models::PackedResourceVertex);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vBytes), verts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glGenBuffers(1, &megaBuffer->ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, megaBuffer->ebo);
        const size_t iBytes = indices.size() * sizeof(std::uint32_t);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(iBytes), indices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        profiling::Count(profiling::Counter::MeshUploadBytes, vBytes + iBytes);
    }
    struct MaterialEntry
    {
        std::shared_ptr<rendering::Material> value;
        std::uint64_t lastUse = 0;
    };
    std::unordered_map<MaterialKey, MaterialEntry, MaterialKeyHash> materials;
    std::uint64_t materialClock = 0;
    // Uniform-path batch lookup (fallback for < GL 4.3).
    std::unordered_multimap<size_t, size_t> batchKeys;
    // SSBO-path batch lookup: keyed by (Model*, lodLevel) regardless of pose/armed state!
    std::unordered_map<std::uint64_t, size_t> ssboBatches;
    std::vector<Batch> batches;
    size_t batchCount = 0;
    models::ResourcePoseSampler poses;

    // Frame bone palette stream for GL 4.3+/4.5 SSBO skinning.
    std::vector<float> boneStream;
    GLuint boneSsbo = 0;
    size_t boneSsboCapacity = 0;
    bool useSsbo = false;
    bool useBaseInstance = false;
    bool useMdi = false;

    struct ModelUniforms
    {
        GLint mvp = -1, cartoon = -1, shadowPass = -1, shadowJitter = -1, shadowSlope = -1, hologramTime = -1;
        GLint bones = -1, useBones = -1, armed = -1, imported = -1;
        GLint pbrBaseArray = -1, pbrNormalArray = -1, pbrOrmArray = -1, damageMask = -1;
        GLint pbrDetailBaseArray = -1, pbrDetailNormalArray = -1, pbrDetailOrmArray = -1;
        GLint assetAlbedoArray = -1, assetNormalArray = -1, assetOrmArray = -1;
        GLint hasPbr = -1, hasPbrDetail = -1, hasAssetAlbedo = -1, hasDamageMask = -1;
        GLint keyDir = -1, keyColor = -1, skyColor = -1, groundColor = -1, rimColor = -1;
        GLint pointLightCount = -1, pointLightPos = -1, pointLightColor = -1;
        GLint projectionBasis = -1, worldOrigin = -1;
        void Initialize(GLuint program)
        {
            mvp = glGetUniformLocation(program, "mvp");
            cartoon = glGetUniformLocation(program, "cartoon");
            shadowPass = glGetUniformLocation(program, "shadowPass");
            shadowJitter = glGetUniformLocation(program, "shadowJitter");
            shadowSlope = glGetUniformLocation(program, "shadowSlope");
            hologramTime = glGetUniformLocation(program, "hologramTime");
            bones = glGetUniformLocation(program, "bones[0]");
            useBones = glGetUniformLocation(program, "useBones");
            armed = glGetUniformLocation(program, "armed");
            imported = glGetUniformLocation(program, "imported");
            pbrBaseArray = glGetUniformLocation(program, "pbrBaseArray");
            pbrNormalArray = glGetUniformLocation(program, "pbrNormalArray");
            pbrOrmArray = glGetUniformLocation(program, "pbrOrmArray");
            pbrDetailBaseArray = glGetUniformLocation(program, "pbrDetailBaseArray");
            pbrDetailNormalArray = glGetUniformLocation(program, "pbrDetailNormalArray");
            pbrDetailOrmArray = glGetUniformLocation(program, "pbrDetailOrmArray");
            assetAlbedoArray = glGetUniformLocation(program, "assetAlbedoArray");
            assetNormalArray = glGetUniformLocation(program, "assetNormalArray");
            assetOrmArray = glGetUniformLocation(program, "assetOrmArray");
            damageMask = glGetUniformLocation(program, "damageMask");
            hasPbr = glGetUniformLocation(program, "hasPbr");
            hasPbrDetail = glGetUniformLocation(program, "hasPbrDetail");
            hasAssetAlbedo = glGetUniformLocation(program, "hasAssetAlbedo");
            hasDamageMask = glGetUniformLocation(program, "hasDamageMask");
            keyDir = glGetUniformLocation(program, "uKeyDir");
            keyColor = glGetUniformLocation(program, "uKeyColor");
            skyColor = glGetUniformLocation(program, "uSkyColor");
            groundColor = glGetUniformLocation(program, "uGroundColor");
            rimColor = glGetUniformLocation(program, "uRimColor");
            pointLightCount = glGetUniformLocation(program, "uPointLightCount");
            pointLightPos = glGetUniformLocation(program, "uPointLightPos[0]");
            pointLightColor = glGetUniformLocation(program, "uPointLightColor[0]");
            projectionBasis = glGetUniformLocation(program, "uProjectionBasis");
            worldOrigin = glGetUniformLocation(program, "uWorldOrigin");
        }
    } uniforms;
    struct PostUniforms
    {
        GLint scene = -1, sceneDepth = -1, bloomTex = -1, hasBloom = -1, texel = -1, clockTime = -1;
        GLint pixelMode = -1, exposure = -1, altitudeFx = -1, atmosphereColor = -1, colorGrade = -1, postParams = -1;
        void Initialize(GLuint program)
        {
            scene = glGetUniformLocation(program, "scene");
            sceneDepth = glGetUniformLocation(program, "sceneDepth");
            bloomTex = glGetUniformLocation(program, "bloomTex");
            hasBloom = glGetUniformLocation(program, "hasBloom");
            texel = glGetUniformLocation(program, "texel");
            clockTime = glGetUniformLocation(program, "clockTime");
            pixelMode = glGetUniformLocation(program, "pixelMode");
            exposure = glGetUniformLocation(program, "exposure");
            altitudeFx = glGetUniformLocation(program, "uAltitudeFx");
            atmosphereColor = glGetUniformLocation(program, "uAtmosphereColor");
            colorGrade = glGetUniformLocation(program, "uColorGrade");
            postParams = glGetUniformLocation(program, "uPostParams");
        }
    } postUniforms;
    struct BloomUniforms
    {
        GLint srcTex = -1, texel = -1, prefilter = -1;
        void Initialize(GLuint program)
        {
            srcTex = glGetUniformLocation(program, "srcTex");
            texel = glGetUniformLocation(program, "texel");
            prefilter = glGetUniformLocation(program, "prefilter");
        }
    } bloomDownUniforms, bloomUpUniforms;
    struct ShadowUniforms
    {
        GLint image = -1, texel = -1, shadowTint = -1;
        void Initialize(GLuint program)
        {
            image = glGetUniformLocation(program, "image");
            texel = glGetUniformLocation(program, "texel");
            shadowTint = glGetUniformLocation(program, "uShadowTint");
        }
    } shadowUniforms;
    struct DarkUniforms
    {
        GLint viewZoom = -1, viewExtent = -1, mapSize = -1, occupancy = -1, depthImage = -1;
        GLint origin = -1, scanner = -1, aim = -1, lightCount = -1, lights = -1;
        void Initialize(GLuint program)
        {
            viewZoom = glGetUniformLocation(program, "viewZoom");
            viewExtent = glGetUniformLocation(program, "viewExtent");
            mapSize = glGetUniformLocation(program, "mapSize");
            occupancy = glGetUniformLocation(program, "occupancy");
            depthImage = glGetUniformLocation(program, "depthImage");
            origin = glGetUniformLocation(program, "origin");
            scanner = glGetUniformLocation(program, "scanner");
            aim = glGetUniformLocation(program, "aim");
            lightCount = glGetUniformLocation(program, "lightCount");
            lights = glGetUniformLocation(program, "lights[0]");
        }
    } darkUniforms;
    struct MaskUniforms
    {
        GLint image = -1, texel = -1, soften = -1;
        void Initialize(GLuint program)
        {
            image = glGetUniformLocation(program, "image");
            texel = glGetUniformLocation(program, "texel");
            soften = glGetUniformLocation(program, "soften");
        }
    } maskUniforms;

    std::vector<Instance> instanceStream;
    size_t instanceBufferCapacity = 0;
    std::vector<std::function<void()>> overlays;
    std::vector<rendering::RenderObject> *owner = nullptr;
    size_t ownerSlot = 0;
    bool collecting = false;
    GLuint program = 0, instancesBuffer = 0, modelVao = 0, fullscreenVao = 0;
    GLuint darkProgram = 0, maskProgram = 0, mapTexture = 0, maskTexture = 0, maskFbo = 0;
    int maskWidth = 0, maskHeight = 0;
    GLint maskFilter = 0;
    GLuint shadowFbo = 0, shadowTexture = 0, shadowComposite = 0;
    int shadowWidth = 0, shadowHeight = 0;
    static constexpr int kBloomMips = 4;
    GLuint bloomDownProgram = 0, bloomUpProgram = 0;
    std::array<GLuint, kBloomMips> bloomFbos = {};
    std::array<GLuint, kBloomMips> bloomTextures = {};
    std::array<int, kBloomMips> bloomWidths = {}, bloomHeights = {};
    bool bloomReady = false;
    bool hdrColor = false;
    GLuint activeFbo = 0;
    std::uint64_t mapRevision = 0;
    bool powered = false;
    rendering::SceneLighting lighting;
    std::vector<rendering::PointLight> pointLights;
    float projIsoY = 18.f;
    float projIsoZ = 44.f;
    bool portraitMode = false;
    float altitudeBlur = 0.f;
    float altitudeFocusDepth = 0.f;
    rendering::FrameStatistics statistics;

    ~MeshData()
    {
        if (shadowFbo)
        {
            glDeleteFramebuffers(1, &shadowFbo);
        }
        if (shadowTexture)
        {
            glDeleteTextures(1, &shadowTexture);
        }
        if (shadowComposite)
        {
            glDeleteProgram(shadowComposite);
        }
        if (bloomDownProgram)
        {
            glDeleteProgram(bloomDownProgram);
        }
        if (bloomUpProgram)
        {
            glDeleteProgram(bloomUpProgram);
        }
        for (int i = 0; i < kBloomMips; ++i)
        {
            if (bloomFbos[i])
            {
                glDeleteFramebuffers(1, &bloomFbos[i]);
            }
            if (bloomTextures[i])
            {
                glDeleteTextures(1, &bloomTextures[i]);
            }
        }
        if (darkProgram)
        {
            glDeleteProgram(darkProgram);
        }
        if (maskProgram)
        {
            glDeleteProgram(maskProgram);
        }
        if (mapTexture)
        {
            glDeleteTextures(1, &mapTexture);
        }
        if (maskTexture)
        {
            glDeleteTextures(1, &maskTexture);
        }
        if (maskFbo)
        {
            glDeleteFramebuffers(1, &maskFbo);
        }
        if (fullscreenVao)
        {
            glDeleteVertexArrays(1, &fullscreenVao);
        }
        if (modelVao)
        {
            glDeleteVertexArrays(1, &modelVao);
        }
        if (boneSsbo)
        {
            glDeleteBuffers(1, &boneSsbo);
        }
        if (indirectBuffer)
        {
            glDeleteBuffers(1, &indirectBuffer);
        }
        meshes.clear();
        resourceBuffers.clear();
        megaBuffer.reset();
        megaSlices.clear();
        if (program)
        {
            glDeleteProgram(program);
        }
        if (instancesBuffer)
        {
            glDeleteBuffers(1, &instancesBuffer);
        }
    }
};

bool Renderer::SubmitModel(const models::Model &model, RenderPoint screen, models::Point scale,
                           const models::Transform3D &transform, float depth, const models::Palette &palette,
                           const models::CharacterPose *pose, float shadowGroundZ, float damage,
                           int *sharedSkinSlot, std::uint8_t visibilityMask, bool forceLod0)
{
    if (!m_meshes->program)
    {
        return false;
    }
    auto offset = renderqueue::GetTranslation();
    screen.x += offset[0];
    screen.y += offset[1];
    depth += offset[2];
    auto &data = *m_meshes;
    auto &mesh = data.meshes[&model];
    if (!mesh)
    {
        mesh = std::make_shared<rendering::Mesh>();
        auto &geometry = *mesh->data;
        std::vector<models::PackedResourceVertex> packedVertices;
        geometry.ground = model.ground;
        const auto &library = models::ModelLibrary::Get();
        geometry.imported = model.resourceId != 0;
        for (size_t joint = 0; joint < models::kMaxSkinBones; ++joint)
        {
            for (size_t axis = 0; axis < 4; ++axis)
            {
                geometry.bindPose[joint * 16 + axis * 5] = 1;
            }
        }
        if (model.resourceId)
        {
            const auto &resource = models::ResourceAssets::Get(model.resourceId);
            geometry.boneCount = resource.boneCount;
            geometry.staticResource = resource.boneCount == 0;
            if (!geometry.staticResource)
            {
                models::ResourceAssets::Sample(model.resourceId, nullptr, geometry.bindPose);
                geometry.identityBindPose = IsIdentitySkin(geometry.bindPose, geometry.boneCount);
            }
            else
            {
                geometry.identityBindPose = true;
            }
            geometry.ground = geometry.ground || resource.name.find("ground/") == 0;
            geometry.holographic = resource.name.find("Transit_AirGuide_") != std::string::npos;
            if (resource.name.rfind("character/", 0) == 0)
            {
                geometry.roughness = .9f;
                geometry.metallic = 0;
            }
            geometry.boundSpan = (std::max)({resource.maximum.x - resource.minimum.x,
                                             resource.maximum.y - resource.minimum.y,
                                             resource.maximum.z - resource.minimum.z});
            if (model.count)
            {
                const auto unpacked = models::ResourceAssets::UnpackLod0Triangles(resource);
                packedVertices.reserve(unpacked.size());
                for (const auto &v : unpacked)
                {
                    packedVertices.push_back(models::ResourceAssets::PackVertex(v));
                }
            }
        }
        else
        {
            geometry.boneCount = unsigned(models::Joint::Count);
            geometry.staticResource = false;
            geometry.identityBindPose = true;
        }
        for (const auto &m : library.grounds)
        {
            if (&model == &m)
            {
                geometry.ground = true;
            }
        }
        for (const auto &m : library.vehicles)
        {
            if (&model == &m.body)
            {
                geometry.roughness = .35f;
                geometry.metallic = .65f;
            }
        }
        auto vertex = [&](models::Point p, models::Point n, const models::Part &part, size_t vIdx = 0) {
            auto surface = part.surface;
            if (surface == models::Surface::Default && part.clothing)
            {
                surface = models::Surface::Fabric;
            }
            if (part.kind == models::PartKind::Glass)
            {
                surface = models::Surface::Glass;
            }
            const auto &col = (part.perVertexColor && vIdx < 8) ? part.vertexColors[vIdx] : part.color;
            const float vu = (part.perVertexColor && vIdx < 8) ? part.vertexUvs[vIdx][0] : 0.f;
            const float vv = (part.perVertexColor && vIdx < 8) ? part.vertexUvs[vIdx][1] : 0.f;
            models::ResourceVertex rv{p.x,
                                      p.y,
                                      p.z,
                                      n.x,
                                      n.y,
                                      n.z,
                                      col[0],
                                      col[1],
                                      col[2],
                                      col[3],
                                      float(part.palette),
                                      float(part.joint),
                                      float(surface),
                                      {float(part.joint), 31, 31, 31},
                                      {1, 0, 0, 0},
                                      vu,
                                      vv,
                                      false};
            packedVertices.push_back(models::ResourceAssets::PackVertex(rv));
        };
        for (size_t i = 0; i < model.count; ++i)
        {
            const auto &part = model.parts[i];
            if (part.kind == models::PartKind::Line)
            {
                auto a = part.points[0], b = part.points[1];
                auto axis = Unit({b.x - a.x, b.y - a.y, b.z - a.z});
                auto u = Unit(
                    Cross(axis, std::fabs(axis.z) > .9f ? models::Point{1, 0, 0} : models::Point{0, 0, 1}));
                auto v = Cross(axis, u);
                float radius = part.width / 88;
                for (int k = 0; k < 8; ++k)
                {
                    float t = k * 6.2831853f / 8, t1 = (k + 1) * 6.2831853f / 8;
                    auto n = models::Point{u.x * std::cos(t) + v.x * std::sin(t),
                                           u.y * std::cos(t) + v.y * std::sin(t),
                                           u.z * std::cos(t) + v.z * std::sin(t)};
                    auto n1 = models::Point{u.x * std::cos(t1) + v.x * std::sin(t1),
                                            u.y * std::cos(t1) + v.y * std::sin(t1),
                                            u.z * std::cos(t1) + v.z * std::sin(t1)};
                    auto at = [&](models::Point p, models::Point n) {
                        return models::Point{p.x + n.x * radius, p.y + n.y * radius, p.z + n.z * radius};
                    };
                    vertex(at(a, n), n, part);
                    vertex(at(b, n), n, part);
                    vertex(at(b, n1), n1, part);
                    vertex(at(a, n), n, part);
                    vertex(at(b, n1), n1, part);
                    vertex(at(a, n1), n1, part);
                }
                continue;
            }
            for (size_t k = 1; k + 1 < part.count; ++k)
            {
                auto a = part.points[0], b = part.points[k], c = part.points[k + 1];
                auto normal =
                    Unit(Cross({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z}));
                for (size_t j : {size_t(0), k, k + 1})
                {
                    auto n = part.normals[j];
                    if (n.x * n.x + n.y * n.y + n.z * n.z < .001f)
                    {
                        n = normal;
                    }
                    vertex(part.points[j], n, part, j);
                }
            }
        }
        const bool sharedGeometry = model.resourceId && !model.count;
        if (sharedGeometry && model.resourceId <= models::ResourceAssets::SharedMeshCount() &&
            !models::ResourceAssets::Get(model.resourceId).IsRosterPart())
        {
            data.EnsureMegaBuffer();
            const auto &slice = data.megaSlices[model.resourceId];
            geometry.buffer = data.megaBuffer;
            geometry.inMegaBuffer = true;
            geometry.baseVertex = slice.baseVertex;
            geometry.lods = slice.lods;
            geometry.indexType = GL_UNSIGNED_INT;
            geometry.hasLods = geometry.lods[1].indexCount < geometry.lods[0].indexCount ||
                               geometry.lods[2].indexCount < geometry.lods[0].indexCount;
        }
        else if (sharedGeometry)
        {
            const auto &resource = models::ResourceAssets::Get(model.resourceId);
            geometry.lods = resource.lods;
            geometry.indexType = resource.indexBytes == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
            geometry.hasLods = geometry.lods[1].indexCount < geometry.lods[0].indexCount ||
                               geometry.lods[2].indexCount < geometry.lods[0].indexCount;
            geometry.buffer = data.resourceBuffers[model.resourceId].lock();
            if (!geometry.buffer)
            {
                geometry.buffer = std::make_shared<rendering::VertexBuffer>();
                glBindVertexArray(0);
                glGenBuffers(1, &geometry.buffer->id);
                glBindBuffer(GL_ARRAY_BUFFER, geometry.buffer->id);
                const size_t vBytes =
                    resource.packedVertices.size() * sizeof(models::PackedResourceVertex);
                glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vBytes), resource.packedVertices.data(),
                             GL_STATIC_DRAW);
                glBindBuffer(GL_ARRAY_BUFFER, 0);
                glGenBuffers(1, &geometry.buffer->ebo);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, geometry.buffer->ebo);
                size_t iBytes = 0;
                if (resource.indexBytes == 2)
                {
                    iBytes = resource.indices16.size() * sizeof(std::uint16_t);
                    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(iBytes), resource.indices16.data(),
                                 GL_STATIC_DRAW);
                }
                else
                {
                    iBytes = resource.indices32.size() * sizeof(std::uint32_t);
                    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(iBytes), resource.indices32.data(),
                                 GL_STATIC_DRAW);
                }
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
                profiling::Count(profiling::Counter::MeshUploadBytes, vBytes + iBytes);
                data.resourceBuffers[model.resourceId] = geometry.buffer;
            }
        }
        else
        {
            if (!packedVertices.empty())
            {
                models::Point mn = {1.e9f, 1.e9f, 1.e9f}, mx = {-1.e9f, -1.e9f, -1.e9f};
                for (const auto &v : packedVertices)
                {
                    mn.x = (std::min)(mn.x, v.x);
                    mx.x = (std::max)(mx.x, v.x);
                    mn.y = (std::min)(mn.y, v.y);
                    mx.y = (std::max)(mx.y, v.y);
                    mn.z = (std::min)(mn.z, v.z);
                    mx.z = (std::max)(mx.z, v.z);
                }
                geometry.boundSpan = (std::max)({mx.x - mn.x, mx.y - mn.y, mx.z - mn.z});
            }
            const models::SubmeshRange full{0, std::uint32_t(packedVertices.size())};
            geometry.lods = {full, full, full, full};
            geometry.buffer = std::make_shared<rendering::VertexBuffer>();
            glBindVertexArray(0);
            glGenBuffers(1, &geometry.buffer->id);
            glBindBuffer(GL_ARRAY_BUFFER, geometry.buffer->id);
            const size_t vBytes = packedVertices.size() * sizeof(models::PackedResourceVertex);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vBytes), packedVertices.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glGenBuffers(1, &geometry.buffer->ebo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, geometry.buffer->ebo);
            size_t iBytes = 0;
            if (packedVertices.size() <= 65535)
            {
                geometry.indexType = GL_UNSIGNED_SHORT;
                std::vector<std::uint16_t> idx(packedVertices.size());
                for (size_t i = 0; i < idx.size(); ++i)
                {
                    idx[i] = std::uint16_t(i);
                }
                iBytes = idx.size() * sizeof(std::uint16_t);
                glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(iBytes), idx.data(), GL_STATIC_DRAW);
            }
            else
            {
                geometry.indexType = GL_UNSIGNED_INT;
                std::vector<std::uint32_t> idx(packedVertices.size());
                for (size_t i = 0; i < idx.size(); ++i)
                {
                    idx[i] = std::uint32_t(i);
                }
                iBytes = idx.size() * sizeof(std::uint32_t);
                glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(iBytes), idx.data(), GL_STATIC_DRAW);
            }
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            profiling::Count(profiling::Counter::MeshUploadBytes, vBytes + iBytes);
        }
    }

    const float worldExtent = mesh->data->boundSpan *
                              (std::max)({std::fabs(scale.x), std::fabs(scale.y), std::fabs(scale.z)});
    const float screenPx = worldExtent * 36.f * tutorial::WorldCamera::zoom;
    const float screenCoverage = screenPx / 800.f;
    if (!forceLod0 && !mesh->data->ground && mesh->data->staticResource && !mesh->data->holographic && model.resourceId &&
        !data.owner && tutorial::WorldCamera::zoom < .75f && screenPx < 7.f)
    {
        ++data.statistics.culledObjects;
        return true;
    }
    std::uint8_t lod = 0;
    if (!forceLod0 && !mesh->data->ground && mesh->data->hasLods)
    {
        if (screenCoverage < .028f)
        {
            lod = 2;
        }
        else if (screenCoverage < .065f)
        {
            lod = 1;
        }
    }

    const float roughness = mesh->data->roughness;
    const float metallic = mesh->data->metallic;
    const bool castsShadow = !mesh->data->ground;
    if (data.owner)
    {
        const MeshData::MaterialKey materialKey{palette, roughness, metallic,
                                                static_cast<unsigned char>(mesh->data->ground ? 1 : 0)};
        constexpr size_t kMaterialCacheLimit = 512;
        auto foundMat = data.materials.find(materialKey);
        if (foundMat == data.materials.end())
        {
            if (data.materials.size() >= kMaterialCacheLimit)
            {
                auto oldest = std::min_element(
                    data.materials.begin(), data.materials.end(),
                    [](const auto &a, const auto &b) { return a.second.lastUse < b.second.lastUse; });
                data.materials.erase(oldest);
            }
            auto mat = std::make_shared<rendering::Material>();
            mat->palette = palette;
            mat->roughness = roughness;
            mat->metallic = metallic;
            mat->castsShadow = castsShadow;
            foundMat = data.materials.emplace(materialKey, MeshData::MaterialEntry{std::move(mat), 0}).first;
        }
        foundMat->second.lastUse = ++data.materialClock;
        if (data.owner->size() <= data.ownerSlot)
        {
            data.owner->resize(data.ownerSlot + 1);
        }
        (*data.owner)[data.ownerSlot++] = {mesh, foundMat->second.value};
    }

    const bool posed = pose && !mesh->data->staticResource;
    const bool armed = pose && pose->armed;
    models::CharacterPose throttledPose;
    const models::CharacterPose *samplePose = pose;
    if (posed && lod > 0)
    {
        throttledPose = *pose;
        const float step = lod >= 2 ? (1.f / 15.f) : (1.f / 30.f);
        throttledPose.animationPhase = std::floor(throttledPose.animationPhase / (step * 10.f)) * (step * 10.f);
        throttledPose.locomotionPhase = std::floor(throttledPose.locomotionPhase / step) * step;
        samplePose = &throttledPose;
    }
    size_t batchIndex = data.batchCount;
    float boneBaseAttr = -1.f;

    if (data.useSsbo)
    {
        const std::uint64_t batchKey = (std::uint64_t(reinterpret_cast<std::uintptr_t>(&model)) << 2) | lod;
        auto foundBatch = data.ssboBatches.find(batchKey);
        if (foundBatch != data.ssboBatches.end())
        {
            batchIndex = foundBatch->second;
        }
        else
        {
            if (data.batchCount == data.batches.size())
            {
                data.batches.emplace_back();
            }
            batchIndex = data.batchCount++;
            auto &batch = data.batches[batchIndex];
            batch.mesh = mesh;
            batch.lod = lod;
            batch.bindPoseSlot = -1;
            batch.instances.clear();
            data.ssboBatches.emplace(batchKey, batchIndex);
        }
        if (posed)
        {
            if (sharedSkinSlot && *sharedSkinSlot >= 0)
            {
                boneBaseAttr = float(*sharedSkinSlot);
                ++data.statistics.skinSlotReuses;
            }
            else
            {
                models::SkinMatrices bones;
                if (!model.resourceId)
                {
                    bones = mesh->data->bindPose;
                    for (size_t j = 0; j < 11; ++j)
                    {
                        models::Point o = {}, x = {1, 0, 0}, y = {0, 1, 0}, z = {0, 0, 1};
                        o = samplePose->Apply(o, models::Joint(j));
                        x = samplePose->Apply(x, models::Joint(j));
                        y = samplePose->Apply(y, models::Joint(j));
                        z = samplePose->Apply(z, models::Joint(j));
                        float matrix[] = {x.x - o.x, x.y - o.y, x.z - o.z, 0, y.x - o.x, y.y - o.y, y.z - o.z, 0,
                                          z.x - o.x, z.y - o.y, z.z - o.z, 0, o.x,       o.y,       o.z,       1};
                        std::copy(matrix, matrix + 16, bones.begin() + j * 16);
                    }
                }
                else
                {
                    data.poses.Sample(model.resourceId, *samplePose, bones);
                }
                const size_t pushBones = (std::max)(
                    size_t(1), (std::min)(size_t(mesh->data->boneCount), size_t(models::kMaxSkinBones)));
                const size_t baseMatrix = data.boneStream.size() / 16;
                data.boneStream.insert(data.boneStream.end(), bones.begin(), bones.begin() + pushBones * 16);
                boneBaseAttr = float(baseMatrix);
                if (sharedSkinSlot)
                {
                    *sharedSkinSlot = int(baseMatrix);
                }
            }
        }
        else if (!mesh->data->identityBindPose)
        {
            auto &batch = data.batches[batchIndex];
            if (batch.bindPoseSlot < 0)
            {
                const size_t pushBones = (std::max)(
                    size_t(1), (std::min)(size_t(mesh->data->boneCount), size_t(models::kMaxSkinBones)));
                batch.bindPoseSlot = int(data.boneStream.size() / 16);
                data.boneStream.insert(data.boneStream.end(), mesh->data->bindPose.begin(),
                                       mesh->data->bindPose.begin() + pushBones * 16);
            }
            boneBaseAttr = float(batch.bindPoseSlot);
        }
    }
    else
    {
        models::SkinMatrices bones;
        const bool needsBones = posed || !mesh->data->identityBindPose;
        if (needsBones)
        {
            if (posed && model.resourceId)
            {
                data.poses.Sample(model.resourceId, *samplePose, bones);
            }
            else
            {
                bones = mesh->data->bindPose;
                for (size_t j = 0; posed && !model.resourceId && j < 11; ++j)
                {
                    models::Point o = {}, x = {1, 0, 0}, y = {0, 1, 0}, z = {0, 0, 1};
                    o = samplePose->Apply(o, models::Joint(j));
                    x = samplePose->Apply(x, models::Joint(j));
                    y = samplePose->Apply(y, models::Joint(j));
                    z = samplePose->Apply(z, models::Joint(j));
                    float matrix[] = {x.x - o.x, x.y - o.y, x.z - o.z, 0, y.x - o.x, y.y - o.y, y.z - o.z, 0,
                                      z.x - o.x, z.y - o.y, z.z - o.z, 0, o.x,       o.y,       o.z,       1};
                    std::copy(matrix, matrix + 16, bones.begin() + j * 16);
                }
            }
        }
        size_t key = std::hash<const models::Model *>{}(&model) ^ (size_t(lod) * 2654435761u);
        if (needsBones)
        {
            key ^= std::hash<std::string_view>{}(
                std::string_view(reinterpret_cast<const char *>(bones.data()), sizeof(bones)));
        }
        const auto candidates = data.batchKeys.equal_range(key);
        for (auto it = candidates.first; it != candidates.second; ++it)
        {
            const auto &batch = data.batches[it->second];
            if (batch.mesh == mesh && batch.lod == lod && batch.armed == armed && batch.posed == needsBones &&
                (!needsBones || std::memcmp(batch.bones.data(), bones.data(), sizeof(bones)) == 0))
            {
                batchIndex = it->second;
                break;
            }
        }
        if (batchIndex == data.batchCount)
        {
            if (data.batchCount == data.batches.size())
            {
                data.batches.emplace_back();
            }
            auto &batch = data.batches[data.batchCount++];
            batch.mesh = mesh;
            batch.lod = lod;
            if (needsBones)
            {
                batch.bones = bones;
            }
            batch.armed = armed;
            batch.posed = needsBones;
            batch.instances.clear();
            data.batchKeys.emplace(key, batchIndex);
        }
    }

    const float clampedDamage = std::clamp(damage, 0.f, 1.f);
    const unsigned int visFlags = (armed ? 1u : 0u) | (unsigned(visibilityMask & 0x7u) << 1u);
    const float finishZ = 1.f;
    MeshData::Instance instance = {
        {screen.x, screen.y, depth, mesh->data->holographic ? 1.f : 0.f},
        {scale.x, scale.y, scale.z, float(visFlags)},
        {transform.yaw, transform.pitch, transform.roll, boneBaseAttr},
        {},
        {},
        {},
        {roughness, metallic, finishZ, (castsShadow ? 1.f : -1.f) * (1.f + clampedDamage)},
        // The fourth component carries the receiver plane without enlarging the instance stream.
        {transform.position.x, transform.position.y, transform.position.z, shadowGroundZ}};
    std::copy(palette.body.begin(), palette.body.end(), instance.body);
    std::copy(palette.accent.begin(), palette.accent.end(), instance.accent);
    std::copy(palette.emission.begin(), palette.emission.end(), instance.emission);
    data.batches[batchIndex].instances.push_back(instance);
    ++data.statistics.objects;
    data.statistics.triangles += unsigned(mesh->data->lods[lod].indexCount / 3);
    if (lod == 1)
    {
        ++data.statistics.lod1Instances;
    }
    else if (lod == 2)
    {
        ++data.statistics.lod2Instances;
    }
    if (!data.collecting)
    {
        DrawModels();
    }
    return true;
}

void Renderer::BindObject(std::vector<rendering::RenderObject> *owner)
{
    auto &d = *m_meshes;
    if (d.owner)
    {
        d.owner->resize(d.ownerSlot);
    }
    d.owner = owner;
    d.ownerSlot = 0;
}
void Renderer::BeginModels()
{
    m_meshes->collecting = true;
}
void Renderer::ReleaseModel(const models::Model &model)
{
    m_meshes->meshes.erase(&model);
}
bool Renderer::DeferOverlay(std::function<void()> draw)
{
    if (!m_meshes->collecting)
    {
        return false;
    }
    const auto offset = renderqueue::GetTranslation();
    m_meshes->overlays.push_back([offset, draw = std::move(draw)]() {
        renderqueue::PushMatrix();
        renderqueue::LoadIdentity();
        renderqueue::Translate(offset[0], offset[1], offset[2]);
        draw();
        renderqueue::PopMatrix();
    });
    return true;
}
void Renderer::EndModels()
{
    BindObject(nullptr);
    DrawModels();
    renderqueue::Flush();
    m_meshes->collecting = false;
    for (auto &draw : m_meshes->overlays)
    {
        draw();
    }
    m_meshes->overlays.clear();
    renderqueue::Flush();
}
const rendering::FrameStatistics &Renderer::GetFrameStatistics() const
{
    return m_meshes->statistics;
}
const PbrTextureBudget &Renderer::GetPbrTextureBudget() const
{
    static const PbrTextureBudget empty{};
    return m_assets ? m_assets->PbrBudget() : empty;
}
void Renderer::SetLighting(const rendering::SceneLighting &lighting)
{
    m_meshes->lighting = lighting;
}
const rendering::SceneLighting &Renderer::GetLighting() const
{
    return m_meshes->lighting;
}
void Renderer::AddPointLight(const rendering::PointLight &light)
{
    if (light.radiusUnits <= .05f || light.intensity <= .001f)
    {
        return;
    }
    const float logicalW =
        m_viewportHeight > 0 ? (std::max)(float(m_width), float(m_height) * float(m_viewportWidth) / float(m_viewportHeight))
                             : float(m_width);
    const float margin = light.radiusUnits * 48.f + 160.f;
    if (light.screenX < -margin || light.screenX > logicalW + margin || light.screenY < -margin ||
        light.screenY > float(m_height) + margin)
    {
        return;
    }
    auto &lights = m_meshes->pointLights;
    if (lights.size() < rendering::kMaxPointLights)
    {
        lights.push_back(light);
        return;
    }
    auto score = [&](const rendering::PointLight &l) {
        const float dx = l.screenX - logicalW * .5f;
        const float dy = l.screenY - float(m_height) * .5f;
        return (l.intensity * l.radiusUnits) / (1.f + (dx * dx + dy * dy) * .00001f);
    };
    const float candidateScore = score(light);
    auto weakest = std::min_element(lights.begin(), lights.end(),
                                    [&](const auto &a, const auto &b) { return score(a) < score(b); });
    if (weakest != lights.end() && candidateScore > score(*weakest))
    {
        *weakest = light;
    }
}
void Renderer::ClearPointLights()
{
    m_meshes->pointLights.clear();
}
void Renderer::SetProjectionBasis(float isoYScale, float isoZScale, bool portraitMode)
{
    m_meshes->projIsoY = isoYScale > 1.f ? isoYScale : 18.f;
    m_meshes->projIsoZ = isoZScale > 1.f ? isoZScale : 44.f;
    m_meshes->portraitMode = portraitMode;
}
void Renderer::SetAltitudeEffects(float blurAmount, float focusDepth01)
{
    m_meshes->altitudeBlur = std::clamp(blurAmount, 0.f, 1.f);
    m_meshes->altitudeFocusDepth = std::clamp(focusDepth01, 0.f, 1.f);
}

void Renderer::DrawModels()
{
    auto &data = *m_meshes;
    if (!data.batchCount)
    {
        return;
    }
    const GLuint originalFbo = data.activeFbo;
    float proj[16], mv[16], mvp[16];
    glGetFloatv(GL_PROJECTION_MATRIX, proj);
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    Multiply4x4(proj, mv, mvp);
    const float holoTime = float(std::fmod(double(GetTickCount64()) * .0018, 6.283185307179586));

    if (!data.instancesBuffer)
    {
        glGenBuffers(1, &data.instancesBuffer);
    }
    // One orphaned upload is reused by ground, shadow and surface passes.
    data.instanceStream.clear();
    for (size_t index = 0; index < data.batchCount; ++index)
    {
        auto &batch = data.batches[index];
        batch.baseInstance = data.instanceStream.size();
        batch.instanceOffset = batch.baseInstance * sizeof(MeshData::Instance);
        data.instanceStream.insert(data.instanceStream.end(), batch.instances.begin(), batch.instances.end());
    }
    const size_t instanceBytes = data.instanceStream.size() * sizeof(MeshData::Instance);
    if (instanceBytes > data.instanceBufferCapacity)
    {
        data.instanceBufferCapacity = (std::max)(instanceBytes, data.instanceBufferCapacity * 2);
    }
    glBindBuffer(GL_ARRAY_BUFFER, data.instancesBuffer);
    glBufferData(GL_ARRAY_BUFFER, data.instanceBufferCapacity, nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, instanceBytes, data.instanceStream.data());
    profiling::Count(profiling::Counter::StreamUploadBytes, instanceBytes);

    if (data.useSsbo && !data.boneStream.empty())
    {
        if (!data.boneSsbo)
        {
            glGenBuffers(1, &data.boneSsbo);
        }
        const size_t boneBytes = data.boneStream.size() * sizeof(float);
        if (boneBytes > data.boneSsboCapacity)
        {
            data.boneSsboCapacity = (std::max)(boneBytes, data.boneSsboCapacity * 2);
        }
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, data.boneSsbo);
        glBufferData(GL_SHADER_STORAGE_BUFFER, data.boneSsboCapacity, nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, boneBytes, data.boneStream.data());
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, data.boneSsbo);
        profiling::Count(profiling::Counter::StreamUploadBytes, boneBytes);
    }

    auto bindModelPass = [&](int shadow) {
        glUseProgram(data.program);
        glBindVertexArray(data.modelVao);
        glUniformMatrix4fv(data.uniforms.mvp, 1, GL_FALSE, mvp);
        glUniform1i(data.uniforms.cartoon, m_style.cartoon ? 1 : 0);
        glUniform1i(data.uniforms.shadowPass, shadow);
        glUniform2f(data.uniforms.shadowJitter, 0, 0);
        const auto &lt = data.lighting;
        const float kLen =
            std::sqrt(lt.keyDirection[0] * lt.keyDirection[0] + lt.keyDirection[1] * lt.keyDirection[1] +
                      lt.keyDirection[2] * lt.keyDirection[2]);
        const float kx = kLen > 1e-4f ? lt.keyDirection[0] / kLen : -.35f;
        const float ky = kLen > 1e-4f ? lt.keyDirection[1] / kLen : -.45f;
        const float kz = kLen > 1e-4f ? lt.keyDirection[2] / kLen : .82f;
        if (data.uniforms.shadowSlope >= 0)
        {
            const float invZ = 1.f / (std::max)(.42f, kz);
            glUniform2f(data.uniforms.shadowSlope, std::clamp(-kx * invZ, -.9f, .9f),
                        std::clamp(-ky * invZ, -.9f, .9f));
        }
        if (data.uniforms.projectionBasis >= 0)
        {
            glUniform3f(data.uniforms.projectionBasis, data.projIsoY, data.projIsoZ, data.portraitMode ? 1.f : 0.f);
        }
        if (data.uniforms.worldOrigin >= 0)
        {
            const auto &ws = tutorial::Game::Get().GetState();
            const float surfCamY = ws.surfaceExploration ? ws.surfaceCameraHeight * data.projIsoZ : 0.f;
            glUniform4f(data.uniforms.worldOrigin, tutorial::WorldCamera::LogicalWidth() * .5f,
                        tutorial::kCanvasHeight * .57f + surfCamY, ws.cameraPosition.x, ws.cameraPosition.y);
        }
        glUniform1f(data.uniforms.hologramTime, holoTime);
        if (data.uniforms.keyDir >= 0)
        {
            glUniform3f(data.uniforms.keyDir, kx, ky, kz);
        }
        if (data.uniforms.keyColor >= 0)
        {
            glUniform4f(data.uniforms.keyColor, lt.keyColor[0], lt.keyColor[1], lt.keyColor[2], lt.keyIntensity);
        }
        if (data.uniforms.skyColor >= 0)
        {
            glUniform4f(data.uniforms.skyColor, lt.skyColor[0], lt.skyColor[1], lt.skyColor[2], lt.ambientIntensity);
        }
        if (data.uniforms.groundColor >= 0)
        {
            glUniform4f(data.uniforms.groundColor, lt.groundColor[0], lt.groundColor[1], lt.groundColor[2],
                        lt.shadowStrength);
        }
        if (data.uniforms.rimColor >= 0)
        {
            glUniform4f(data.uniforms.rimColor, lt.rimColor[0], lt.rimColor[1], lt.rimColor[2], lt.rimIntensity);
        }
        const int lightCount = shadow == 0 ? int((std::min)(data.pointLights.size(), size_t(rendering::kMaxPointLights))) : 0;
        if (data.uniforms.pointLightCount >= 0)
        {
            glUniform1i(data.uniforms.pointLightCount, lightCount);
        }
        if (lightCount > 0 && data.uniforms.pointLightPos >= 0 && data.uniforms.pointLightColor >= 0)
        {
            std::array<float, rendering::kMaxPointLights * 4> posBuf{};
            std::array<float, rendering::kMaxPointLights * 4> colBuf{};
            for (int i = 0; i < lightCount; ++i)
            {
                const auto &pl = data.pointLights[size_t(i)];
                posBuf[size_t(i) * 4 + 0] = pl.screenX;
                posBuf[size_t(i) * 4 + 1] = pl.screenY;
                posBuf[size_t(i) * 4 + 2] = pl.heightUnits;
                posBuf[size_t(i) * 4 + 3] = pl.radiusUnits;
                colBuf[size_t(i) * 4 + 0] = pl.r;
                colBuf[size_t(i) * 4 + 1] = pl.g;
                colBuf[size_t(i) * 4 + 2] = pl.b;
                colBuf[size_t(i) * 4 + 3] = pl.intensity;
            }
            glUniform4fv(data.uniforms.pointLightPos, lightCount, posBuf.data());
            glUniform4fv(data.uniforms.pointLightColor, lightCount, colBuf.data());
            data.statistics.pointLights = unsigned(lightCount);
        }
        const bool pbrReady = shadow == 0 && m_assets && m_assets->HasPbrTextures();
        const bool pbrDetailReady = shadow == 0 && m_assets && m_assets->HasPbrDetailTextures();
        const bool assetAlbedoReady = shadow == 0 && m_assets && m_assets->HasAssetAlbedoTextures();
        const bool dmgReady = shadow == 0 && m_assets && m_assets->HasDamageMask();
        if (data.uniforms.hasPbr >= 0)
        {
            glUniform1i(data.uniforms.hasPbr, pbrReady ? 1 : 0);
        }
        if (data.uniforms.hasPbrDetail >= 0)
        {
            glUniform1i(data.uniforms.hasPbrDetail, pbrDetailReady ? 1 : 0);
        }
        if (data.uniforms.hasAssetAlbedo >= 0)
        {
            glUniform1i(data.uniforms.hasAssetAlbedo, assetAlbedoReady ? 1 : 0);
        }
        if (data.uniforms.hasDamageMask >= 0)
        {
            glUniform1i(data.uniforms.hasDamageMask, dmgReady ? 1 : 0);
        }
        // Array and 2D samplers need distinct units even when their optional texture is absent.
        glUniform1i(data.uniforms.pbrBaseArray, 1);
        glUniform1i(data.uniforms.pbrNormalArray, 2);
        glUniform1i(data.uniforms.pbrOrmArray, 3);
        glUniform1i(data.uniforms.damageMask, 4);
        glUniform1i(data.uniforms.pbrDetailBaseArray, 5);
        glUniform1i(data.uniforms.pbrDetailNormalArray, 6);
        glUniform1i(data.uniforms.pbrDetailOrmArray, 7);
        glUniform1i(data.uniforms.assetAlbedoArray, 8);
        glUniform1i(data.uniforms.assetNormalArray, 9);
        glUniform1i(data.uniforms.assetOrmArray, 10);
        if (pbrReady)
        {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrBaseArray());
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrNormalArray());
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrOrmArray());
        }
        if (dmgReady)
        {
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, m_assets->DamageMaskTexture());
        }
        if (pbrDetailReady)
        {
            glActiveTexture(GL_TEXTURE5);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrDetailBaseArray());
            glActiveTexture(GL_TEXTURE6);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrDetailNormalArray());
            glActiveTexture(GL_TEXTURE7);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->PbrDetailOrmArray());
        }
        if (assetAlbedoReady)
        {
            glActiveTexture(GL_TEXTURE8);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->AssetAlbedoArray());
            glActiveTexture(GL_TEXTURE9);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->AssetNormalArray());
            glActiveTexture(GL_TEXTURE10);
            glBindTexture(GL_TEXTURE_2D_ARRAY, m_assets->AssetOrmArray());
        }
        if (pbrReady || pbrDetailReady || assetAlbedoReady || dmgReady)
        {
            glActiveTexture(GL_TEXTURE0);
        }
        if (data.useBaseInstance)
        {
            glBindBuffer(GL_ARRAY_BUFFER, data.instancesBuffer);
            for (unsigned int a = 4; a < 12; ++a)
            {
                glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(MeshData::Instance),
                                      reinterpret_cast<void *>(size_t(a - 4) * 16));
            }
        }
    };

    auto bindMeshBuffer = [](GLuint vbo, GLuint ebo) {
        using V = models::PackedResourceVertex;
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void *>(offsetof(V, x)));
        glVertexAttribPointer(1, 2, GL_SHORT, GL_TRUE, sizeof(V), reinterpret_cast<void *>(offsetof(V, nx)));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V),
                              reinterpret_cast<void *>(offsetof(V, r)));
        glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(V),
                              reinterpret_cast<void *>(offsetof(V, palette)));
        glVertexAttribPointer(12, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(V),
                              reinterpret_cast<void *>(offsetof(V, joints)));
        glVertexAttribPointer(13, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V),
                              reinterpret_cast<void *>(offsetof(V, weights)));
        glVertexAttribPointer(14, 2, GL_HALF_FLOAT, GL_FALSE, sizeof(V),
                              reinterpret_cast<void *>(offsetof(V, u)));
    };

    auto drawPass = [&](int pass) {
        GLuint boundMeshBuffer = 0;
        int boundImported = -1;
        if (data.useMdi && data.megaBuffer)
        {
            data.indirectCommands.clear();
            size_t totalInstances = 0, totalVerts = 0, instancedBatches = 0;
            for (size_t index = 0; index < data.batchCount; ++index)
            {
                auto &batch = data.batches[index];
                auto &mesh = *batch.mesh->data;
                if (mesh.ground != (pass == 0) || !mesh.inMegaBuffer || batch.instances.empty())
                {
                    continue;
                }
                const auto &range =
                    mesh.lods[pass == 1 ? size_t(models::LodLevel::ShadowProxy) : size_t(batch.lod)];
                if (range.indexCount == 0)
                {
                    continue;
                }
                data.indirectCommands.push_back({range.indexCount, GLuint(batch.instances.size()),
                                                 range.firstIndex, mesh.baseVertex,
                                                 GLuint(batch.baseInstance)});
                totalInstances += batch.instances.size();
                totalVerts += size_t(range.indexCount) * batch.instances.size();
                if (batch.instances.size() > 1)
                {
                    ++instancedBatches;
                }
            }
            if (!data.indirectCommands.empty())
            {
                boundMeshBuffer = data.megaBuffer->id;
                bindMeshBuffer(data.megaBuffer->id, data.megaBuffer->ebo);
                glUniform1i(data.uniforms.imported, 1);
                boundImported = 1;
                if (!data.indirectBuffer)
                {
                    glGenBuffers(1, &data.indirectBuffer);
                }
                const size_t cmdBytes =
                    data.indirectCommands.size() * sizeof(MeshData::DrawElementsIndirectCommand);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, data.indirectBuffer);
                if (cmdBytes > data.indirectCapacity)
                {
                    data.indirectCapacity = (std::max)(cmdBytes, data.indirectCapacity * 2);
                    glBufferData(GL_DRAW_INDIRECT_BUFFER, GLsizeiptr(data.indirectCapacity), nullptr, GL_STREAM_DRAW);
                }
                glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, GLsizeiptr(cmdBytes), data.indirectCommands.data());
                glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr,
                                            GLsizei(data.indirectCommands.size()), 0);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
                profiling::Count(profiling::Counter::DrawCalls);
                profiling::Count(profiling::Counter::RenderedInstances, totalInstances);
                profiling::Count(profiling::Counter::SubmittedVertices, totalVerts);
                ++data.statistics.drawCalls;
                if (pass == 1)
                {
                    ++data.statistics.shadowDraws;
                    data.statistics.shadowTriangles += unsigned(totalVerts / 3);
                }
                if (instancedBatches > 0)
                {
                    data.statistics.instancedDraws += unsigned(instancedBatches);
                    profiling::Count(profiling::Counter::InstancedDrawCalls, instancedBatches);
                }
            }
        }
        for (size_t index = 0; index < data.batchCount; ++index)
        {
            auto &batch = data.batches[index];
            auto &mesh = *batch.mesh->data;
            if (mesh.ground != (pass == 0) || batch.instances.empty() ||
                (data.useMdi && data.megaBuffer && mesh.inMegaBuffer))
            {
                continue;
            }
            const auto &range =
                mesh.lods[pass == 1 ? size_t(models::LodLevel::ShadowProxy) : size_t(batch.lod)];
            if (range.indexCount == 0)
            {
                continue;
            }
            const GLuint meshBuf = mesh.buffer ? mesh.buffer->id : 0;
            const GLuint meshEbo = mesh.buffer ? mesh.buffer->ebo : 0;
            if (meshBuf != boundMeshBuffer)
            {
                boundMeshBuffer = meshBuf;
                bindMeshBuffer(meshBuf, meshEbo);
            }
            if (!data.useBaseInstance)
            {
                glBindBuffer(GL_ARRAY_BUFFER, data.instancesBuffer);
                for (unsigned int a = 4; a < 12; ++a)
                {
                    glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(MeshData::Instance),
                                          reinterpret_cast<void *>(batch.instanceOffset + size_t(a - 4) * 16));
                }
            }
            const int imp = mesh.imported ? 1 : 0;
            if (imp != boundImported)
            {
                glUniform1i(data.uniforms.imported, imp);
                boundImported = imp;
            }
            if (!data.useSsbo)
            {
                glUniform1i(data.uniforms.useBones, batch.posed ? 1 : 0);
                if (batch.posed)
                {
                    glUniformMatrix4fv(data.uniforms.bones, GLsizei(models::kMaxSkinBones), GL_FALSE,
                                       batch.bones.data());
                }
                glUniform1i(data.uniforms.armed, batch.armed ? 1 : 0);
            }
            const size_t idxStride = mesh.indexType == GL_UNSIGNED_SHORT ? 2u : 4u;
            const void *idxOffset = reinterpret_cast<const void *>(size_t(range.firstIndex) * idxStride);
            if (data.useBaseInstance && mesh.baseVertex != 0 &&
                glDrawElementsInstancedBaseVertexBaseInstance != nullptr)
            {
                glDrawElementsInstancedBaseVertexBaseInstance(
                    GL_TRIANGLES, GLsizei(range.indexCount), mesh.indexType, idxOffset,
                    GLsizei(batch.instances.size()), mesh.baseVertex, GLuint(batch.baseInstance));
            }
            else if (data.useBaseInstance && mesh.baseVertex == 0 &&
                     glDrawElementsInstancedBaseInstance != nullptr)
            {
                glDrawElementsInstancedBaseInstance(GL_TRIANGLES, GLsizei(range.indexCount), mesh.indexType,
                                                    idxOffset, GLsizei(batch.instances.size()),
                                                    GLuint(batch.baseInstance));
            }
            else if (mesh.baseVertex != 0 && glDrawElementsInstancedBaseVertex != nullptr)
            {
                glDrawElementsInstancedBaseVertex(GL_TRIANGLES, GLsizei(range.indexCount), mesh.indexType,
                                                  idxOffset, GLsizei(batch.instances.size()),
                                                  mesh.baseVertex);
            }
            else
            {
                glDrawElementsInstanced(GL_TRIANGLES, GLsizei(range.indexCount), mesh.indexType, idxOffset,
                                        GLsizei(batch.instances.size()));
            }
            profiling::Count(profiling::Counter::DrawCalls);
            profiling::Count(profiling::Counter::RenderedInstances, batch.instances.size());
            profiling::Count(profiling::Counter::SubmittedVertices,
                             size_t(range.indexCount) * batch.instances.size());
            ++data.statistics.drawCalls;
            if (pass == 1)
            {
                ++data.statistics.shadowDraws;
                data.statistics.shadowTriangles +=
                    unsigned((size_t(range.indexCount) * batch.instances.size()) / 3);
            }
            if (batch.instances.size() > 1)
            {
                ++data.statistics.instancedDraws;
                profiling::Count(profiling::Counter::InstancedDrawCalls);
            }
        }
    };

    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    bindModelPass(0);
    drawPass(0);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    renderqueue::Flush();

    if (!data.portraitMode)
    {
        const int width = (std::min)(1280, m_renderWidth), height = (std::min)(800, m_renderHeight);
        if (!data.shadowTexture)
        {
            glGenTextures(1, &data.shadowTexture);
        }
        if (!data.shadowFbo)
        {
            glGenFramebuffers(1, &data.shadowFbo);
        }
        if (data.shadowWidth != width || data.shadowHeight != height)
        {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, data.shadowTexture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, data.shadowFbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, data.shadowTexture, 0);
            data.shadowWidth = width;
            data.shadowHeight = height;
        }
        else
        {
            glBindFramebuffer(GL_FRAMEBUFFER, data.shadowFbo);
        }
        glViewport(0, 0, width, height);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glBlendEquation(GL_MAX);
        glBlendFunc(GL_ONE, GL_ONE);
        bindModelPass(1);
        drawPass(1);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, originalFbo);
        if (originalFbo)
        {
            glViewport(0, 0, m_renderWidth, m_renderHeight);
        }
        else
        {
            SetPresentationViewport();
        }
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(data.shadowComposite);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, data.shadowTexture);
        glUniform1i(data.shadowUniforms.image, 0);
        glUniform2f(data.shadowUniforms.texel, 1.f / width, 1.f / height);
        if (data.shadowUniforms.shadowTint >= 0)
        {
            glUniform3f(data.shadowUniforms.shadowTint, data.lighting.shadowTint[0], data.lighting.shadowTint[1],
                        data.lighting.shadowTint[2]);
        }
        glBindVertexArray(data.fullscreenVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        profiling::Count(profiling::Counter::DrawCalls);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    bindModelPass(0);
    drawPass(2);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    for (size_t index = 0; index < data.batchCount; ++index)
    {
        data.batches[index].instances.clear();
        data.batches[index].mesh.reset();
        data.batches[index].bindPoseSlot = -1;
    }
    data.batchCount = 0;
    data.batchKeys.clear();
    data.ssboBatches.clear();
    data.boneStream.clear();
}

bool Renderer::DrawMineDarkness()
{
    auto &mine = game::GameLevels::Mine();
    auto &state = mine.GetState();
    if (!HasPostProcessing() || !m_meshes->darkProgram || state.tiles.empty())
    {
        return false;
    }
    auto &d = *m_meshes;
    renderqueue::Flush();
    const int width = (std::min)(1280, m_renderWidth), height = (std::min)(800, m_renderHeight);
    if (!d.maskTexture)
    {
        glGenTextures(1, &d.maskTexture);
    }
    if (!d.maskFbo)
    {
        glGenFramebuffers(1, &d.maskFbo);
    }
    const GLint filter = m_style.resolution == WorldResolution::Native ? GL_LINEAR : GL_NEAREST;
    if (d.maskWidth != width || d.maskHeight != height)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, d.maskTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, d.maskFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, d.maskTexture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        d.maskWidth = width;
        d.maskHeight = height;
        d.maskFilter = filter;
    }
    else
    {
        if (d.maskFilter != filter)
        {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, d.maskTexture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
            d.maskFilter = filter;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, d.maskFbo);
    }
    if (!d.mapTexture)
    {
        glGenTextures(1, &d.mapTexture);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, d.mapTexture);
    bool powered = state.quest.IsPowerBypassed();
    if (d.mapRevision != state.mapRevision || d.powered != powered)
    {
        std::vector<unsigned char> cells(game::kMapSize * game::kMapSize);
        for (int y = 0; y < game::kMapSize; ++y)
        {
            for (int x = 0; x < game::kMapSize; ++x)
            {
                cells[y * game::kMapSize + x] = mine.Map().IsWalkable(x, y) ? 0 : 255;
            }
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, game::kMapSize, game::kMapSize, 0, GL_RED, GL_UNSIGNED_BYTE,
                     cells.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        d.mapRevision = state.mapRevision;
        d.powered = powered;
    }
    auto &world = tutorial::Game::Get().GetState();
    auto origin = tutorial::Drawing::WorldToScreen(0, 0);
    std::array<float, 4> lights[24];
    int lightCount = 0;
    auto pushLight = [&](float x, float y, float r, float w) {
        if (lightCount < 24)
        {
            lights[lightCount++] = {x, y, r, w};
        }
    };
    pushLight(world.playerPosition.x, world.playerPosition.y, 2.8f, .8f);
    pushLight(world.playerPosition.x, world.playerPosition.y, 12.f, 1.f);
    // Pattern glow must illuminate warnings in the GPU darkness mask as well as the CPU fallback.
    // Reserve slots before muzzle/tracer lights; the fixed light budget remains 24.
    for (const auto &enemy : state.enemies)
        if (enemy.health > 0 && enemy.phase != game::MineAttackPhase::Idle && enemy.phase != game::MineAttackPhase::Recovery)
            pushLight(enemy.position.x,enemy.position.y,12.f,.7f);
    for (const auto &lamp : state.lights)
    {
        if (!lamp.needsPower || powered)
        {
            pushLight(lamp.position.x, lamp.position.y, lamp.radius, 1.f);
        }
    }
    if (state.muzzleFlash > 0)
    {
        pushLight(world.playerPosition.x, world.playerPosition.y, 3.5f, 1.f);
    }
    if (state.riaCombat.muzzleFlash > 0)
    {
        pushLight(state.riaPosition.x, state.riaPosition.y, 3.f, 1.f);
    }
    for (const auto &npc : state.survivors)
    {
        if (npc.combat.muzzleFlash > 0)
        {
            pushLight(npc.position.x, npc.position.y, 3.f, 1.f);
        }
    }
    for (const auto &tracer : state.tracers)
    {
        pushLight(tracer.end.x, tracer.end.y, 1.3f, tracer.remaining / .12f);
    }
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glUseProgram(d.darkProgram);
    glUniform1f(d.darkUniforms.viewZoom, tutorial::WorldCamera::zoom);
    if (d.darkUniforms.viewExtent >= 0)
    {
        glUniform2f(d.darkUniforms.viewExtent, tutorial::WorldCamera::LogicalWidth(), float(tutorial::kCanvasHeight));
    }
    glUniform1f(d.darkUniforms.mapSize, float(game::kMapSize));
    glUniform1i(d.darkUniforms.occupancy, 0);
    glUniform1i(d.darkUniforms.depthImage, 1);
    glUniform2f(d.darkUniforms.origin, origin.x, origin.y);
    glUniform4f(d.darkUniforms.scanner, state.scannerOrigin.x, state.scannerOrigin.y, state.scannerRadius,
                state.scannerSeconds > 0 ? (std::min)(1.f, state.scannerSeconds / .3f) : 0);
    float angle = mine.Lighting().FlashlightAngle();
    glUniform2f(d.darkUniforms.aim, std::cos(angle), std::sin(angle));
    glUniform1i(d.darkUniforms.lightCount, lightCount);
    glUniform4fv(d.darkUniforms.lights, lightCount, lights[0].data());
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_sceneDepth);
    glBindVertexArray(d.fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    profiling::Count(profiling::Counter::DrawCalls);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    SetPresentationViewport();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(d.maskProgram);
    glBindTexture(GL_TEXTURE_2D, d.maskTexture);
    glUniform1i(d.maskUniforms.image, 0);
    glUniform2f(d.maskUniforms.texel, 1.f / width, 1.f / height);
    glUniform1i(d.maskUniforms.soften, m_style.resolution == WorldResolution::Native ? 1 : 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    profiling::Count(profiling::Counter::DrawCalls);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

Renderer::Renderer(int width, int height)
    : m_width(width), m_height(height), m_viewportWidth(width), m_viewportHeight(height),
      m_renderWidth(width), m_renderHeight(height), m_meshes(new MeshData()), m_assets(new RenderAssets())
{
    const char *glslVersion = GLEW_VERSION_4_5   ? "#version 450 core\n"
                              : GLEW_VERSION_4_3 ? "#version 430 core\n"
                                                 : "#version 330 core\n";
    auto compileCore = [&](const char *vsBody, const char *fsBody) -> GLuint {
        const std::string vs = std::string(glslVersion) + vsBody;
        const std::string fs = std::string(glslVersion) + fsBody;
        return CompileProgram(vs.c_str(), fs.c_str());
    };
    if (GLEW_VERSION_3_3)
    {
        glGenVertexArrays(1, &m_meshes->fullscreenVao);
        glGenVertexArrays(1, &m_meshes->modelVao);
        glBindVertexArray(m_meshes->modelVao);
        for (GLuint a = 0; a < 15; ++a)
        {
            glEnableVertexAttribArray(a);
            glVertexAttribDivisor(a, (a >= 4 && a < 12) ? 1 : 0);
        }
        glBindVertexArray(0);

        m_meshes->useBaseInstance = GLEW_VERSION_4_2 && glDrawElementsInstancedBaseInstance != nullptr &&
                                    glDrawElementsInstancedBaseVertexBaseInstance != nullptr;
        const std::string meshFragFull =
            std::string(kMeshFragmentBodyA) + kMeshFragmentBodyWater + kMeshFragmentBodyB;
        if (GLEW_VERSION_4_3 && glBindBufferBase != nullptr)
        {
            m_meshes->program = compileCore(kMeshVertexSsboBody, meshFragFull.c_str());
            m_meshes->useSsbo = m_meshes->program != 0;
        }
        const char *glVendor = reinterpret_cast<const char *>(glGetString(GL_VENDOR));
        const bool isIntelGpu = glVendor && (std::strstr(glVendor, "Intel") != nullptr ||
                                             std::strstr(glVendor, "INTEL") != nullptr);
        m_meshes->useMdi = GLEW_VERSION_4_5 && !isIntelGpu && glMultiDrawElementsIndirect != nullptr &&
                           m_meshes->useSsbo && m_meshes->useBaseInstance;
        if (!m_meshes->program)
        {
            m_meshes->useSsbo = false;
            m_meshes->program = compileCore(kMeshVertexUniformBody, meshFragFull.c_str());
        }
        if (m_meshes->program)
        {
            m_meshes->uniforms.Initialize(m_meshes->program);
        }
        m_meshes->darkProgram = compileCore(kFullscreenVertexBody, kDarkFragmentBody);
        if (m_meshes->darkProgram)
        {
            m_meshes->darkUniforms.Initialize(m_meshes->darkProgram);
        }
        m_meshes->maskProgram = compileCore(kFullscreenVertexBody, kMaskCompositeFragmentBody);
        if (m_meshes->maskProgram)
        {
            m_meshes->maskUniforms.Initialize(m_meshes->maskProgram);
        }
        m_meshes->shadowComposite = compileCore(kFullscreenVertexBody, kSoftShadowFragmentBody);
        if (m_meshes->shadowComposite)
        {
            m_meshes->shadowUniforms.Initialize(m_meshes->shadowComposite);
        }
        m_meshes->bloomDownProgram = compileCore(kFullscreenVertexBody, kBloomDownFragmentBody);
        if (m_meshes->bloomDownProgram)
        {
            m_meshes->bloomDownUniforms.Initialize(m_meshes->bloomDownProgram);
        }
        m_meshes->bloomUpProgram = compileCore(kFullscreenVertexBody, kBloomUpFragmentBody);
        if (m_meshes->bloomUpProgram)
        {
            m_meshes->bloomUpUniforms.Initialize(m_meshes->bloomUpProgram);
        }
        m_effectProgram = compileCore(kEffectVertexBody, kEffectFragmentBody);
        m_authoredSurfaceEffects = m_effectProgram != 0;
        if (m_assets && m_assets->HasEffectTextures())
        {
            renderqueue::SetEffectTextures(m_assets->EffectMasksTexture(), m_assets->WaterFlowTexture());
        }
    }
    if (GLEW_VERSION_3_0)
    {
        CreatePostProcessing();
    }
    if (!m_effectProgram && GLEW_VERSION_2_0)
    {
        const char *vertex = R"GLSL(
#version 120
varying vec2 uv;
varying vec4 tint;
void main() { gl_Position=gl_ModelViewProjectionMatrix*gl_Vertex; uv=gl_MultiTexCoord0.xy; tint=gl_Color; }
)GLSL";
        const char *fragment = R"GLSL(
#version 120
uniform float seconds;
uniform int effect;
varying vec2 uv;
varying vec4 tint;
void main() {
    if(effect==0) {
        float wave=sin(uv.x*25.0+uv.y*13.0-seconds*2.2)*0.5+0.5;
        float ripple=sin(length(uv-0.5)*48.0-seconds*3.0)*0.5+0.5;
        vec3 water=mix(vec3(0.025,0.13,0.19),vec3(0.12,0.52,0.59),pow(wave*ripple,3.0));
        gl_FragColor=vec4(water,0.86);
    } else if(effect==1) {
        float height=1.0-uv.y;
        float sway=sin(height*12.0-seconds*6.0)*0.09*height;
        float width=(1.0-height)*0.35+0.035;
        float flame=1.0-smoothstep(width*0.3,width,abs(uv.x-0.5+sway));
        flame*=smoothstep(0.0,0.08,uv.y)*smoothstep(0.0,0.1,height);
        vec3 color=mix(vec3(1.0,0.22,0.035),vec3(1.0,0.9,0.3),flame*(1.0-height));
        gl_FragColor=vec4(color,flame);
    } else if(effect==3) {
        float t=uv.x,y=uv.y-.5;
        float envelope=smoothstep(0.,.07,t)*pow(max(0.,1.-t),1.35);
        float separation=.19*pow(1.-t,1.7);
        float width=.045+.045*sin(t*3.14159);
        float sway=sin(t*18.-seconds*17.)*.012*t;
        float cores=exp(-pow((y-separation+sway)/width,2.))+exp(-pow((y+separation+sway)/width,2.));
        float halo=exp(-pow(y/(.26*pow(1.-t,.7)+.012),2.))*envelope;
        float alpha=clamp(cores*envelope*.93+halo*.37,0.,1.)*tint.a;
        vec3 outer=mix(vec3(.035,.16,.68),tint.rgb,.40);
        vec3 inner=mix(tint.rgb,vec3(.55,1.,1.),.60);
        gl_FragColor=vec4(mix(outer,inner,clamp(cores*envelope,0.,1.)),alpha);
    } else {
        float radius=length((uv-0.5)*2.0);
        float ring=1.0-smoothstep(0.02,0.11,abs(radius-0.78));
        gl_FragColor=vec4(0.35,0.93,1.0,ring*0.8);
    }
}
)GLSL";
        m_effectProgram = CompileProgram(vertex, fragment);
    }
}

Renderer::~Renderer()
{
    if (m_msaaFramebuffer)
    {
        glDeleteFramebuffers(1, &m_msaaFramebuffer);
        glDeleteRenderbuffers(1, &m_msaaColor);
        glDeleteRenderbuffers(1, &m_msaaDepth);
    }
    if (m_sceneDepth)
    {
        glDeleteTextures(1, &m_sceneDepth);
    }
    if (m_effectProgram)
    {
        glDeleteProgram(m_effectProgram);
    }
    if (m_postProgram)
    {
        glDeleteProgram(m_postProgram);
    }
    if (m_sceneFramebuffer)
    {
        glDeleteFramebuffers(1, &m_sceneFramebuffer);
    }
    if (m_sceneTexture)
    {
        glDeleteTextures(1, &m_sceneTexture);
    }
}
bool Renderer::IsInitialized() const
{
    return m_assets != nullptr;
}
bool Renderer::HasPostProcessing() const
{
    return m_sceneFramebuffer && m_postProgram;
}
unsigned int Renderer::CompileProgram(const char *vertex, const char *fragment)
{
    profiling::Scope timer(profiling::Timer::ShaderCompile);
    GLuint shaders[] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
    const char *sources[] = {vertex, fragment};
    bool valid = true;
    for (int i = 0; i < 2; ++i)
    {
        if (!shaders[i])
        {
            valid = false;
            continue;
        }
        glShaderSource(shaders[i], 1, &sources[i], nullptr);
        glCompileShader(shaders[i]);
        GLint compiled = 0;
        glGetShaderiv(shaders[i], GL_COMPILE_STATUS, &compiled);
        if (!compiled)
        {
            char log[2048] = {};
            glGetShaderInfoLog(shaders[i], sizeof(log), nullptr, log);
            std::fprintf(stderr, "후처리 셰이더 오류: %s\n", log);
            valid = false;
        }
    }
    GLuint program = valid ? glCreateProgram() : 0;
    if (program)
    {
        for (GLuint shader : shaders)
        {
            glAttachShader(program, shader);
        }
        const char *attributes[] = {
            "vertexPosition", "vertexOctNormal",     "vertexColor",  "vertexInfo",     "instanceAnchor",
            "instanceScale",  "instanceRotation",    "instanceBody", "instanceAccent", "instanceEmission",
            "instanceFinish", "instanceTranslation", "vertexJoints", "vertexWeights",  "vertexUv"};
        for (GLuint a = 0; a < 15; ++a)
        {
            glBindAttribLocation(program, a, attributes[a]);
        }
        glLinkProgram(program);
        GLint linked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            char log[2048] = {};
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            std::fprintf(stderr, "후처리 연결 오류: %s\n", log);
            glDeleteProgram(program);
            program = 0;
        }
    }
    for (GLuint shader : shaders)
    {
        if (shader)
        {
            glDeleteShader(shader);
        }
    }
    return program;
}
// ============================================================================
// RenderStyle / Renderer — world resolution is independent of logical UI/input
// ============================================================================
float RenderStyle::Shade(float diffuse, bool cartoon)
{
    diffuse = (std::max)(0.f, (std::min)(1.f, diffuse));
    return cartoon ? (diffuse < .22f ? .46f : diffuse < .65f ? .72f : 1.f) : .48f + .52f * diffuse;
}
const RenderStyle &Renderer::GetStyle() const
{
    return m_style;
}
int Renderer::GetRenderWidth() const
{
    return m_renderWidth;
}
int Renderer::GetRenderHeight() const
{
    return m_renderHeight;
}
void Renderer::SetStyle(RenderStyle style)
{
    if (style.cartoon != m_style.cartoon)
    {
        rendercache::Clear();
    }
    int divisor = int(style.resolution);
    if (divisor != 1 && divisor != 2 && divisor != 4)
    {
        style.resolution = WorldResolution::Native;
    }
    if (!HasPostProcessing())
    {
        style.resolution = WorldResolution::Native;
    }
    bool resize = style.resolution != m_style.resolution || style.antialiasing != m_style.antialiasing;
    m_style = style;
    if (resize)
    {
        renderqueue::Flush();
        m_renderWidth = m_width / int(style.resolution);
        m_renderHeight = m_height / int(style.resolution);
        CreatePostProcessing();
        if (!HasPostProcessing())
        {
            m_style.resolution = WorldResolution::Native;
            m_renderWidth = m_width;
            m_renderHeight = m_height;
        }
    }
}
void Renderer::CreatePostProcessing()
{
    if (m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return;
    }
    if (!m_postProgram)
    {
        const char *glslVersion = GLEW_VERSION_4_5   ? "#version 450 core\n"
                              : GLEW_VERSION_4_3 ? "#version 430 core\n"
                                                 : "#version 330 core\n";
        const std::string vs = std::string(glslVersion) + kFullscreenVertexBody;
        const std::string fs = std::string(glslVersion) + kPostFragmentBody;
        m_postProgram = CompileProgram(vs.c_str(), fs.c_str());
        if (m_postProgram)
        {
            m_meshes->postUniforms.Initialize(m_postProgram);
        }
    }
    if (!m_postProgram)
    {
        return;
    }
    if (!m_sceneTexture)
    {
        glGenTextures(1, &m_sceneTexture);
    }
    GLint filter = m_style.resolution == WorldResolution::Native ? GL_LINEAR : GL_NEAREST;
    if (!m_sceneFramebuffer)
    {
        glGenFramebuffers(1, &m_sceneFramebuffer);
    }
    if (!m_sceneDepth)
    {
        glGenTextures(1, &m_sceneDepth);
    }
    glBindTexture(GL_TEXTURE_2D, m_sceneDepth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, m_renderWidth, m_renderHeight, 0, GL_DEPTH_COMPONENT,
                 GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    auto configureSceneColor = [&](GLenum internalFormat, GLenum pixelType) -> bool {
        glBindTexture(GL_TEXTURE_2D, m_sceneTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, m_renderWidth, m_renderHeight, 0, GL_RGBA, pixelType, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_sceneFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sceneTexture, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_sceneDepth, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    };
    m_meshes->hdrColor = GLEW_VERSION_3_0 && configureSceneColor(GL_RGBA16F, GL_HALF_FLOAT);
    bool sceneComplete = m_meshes->hdrColor || configureSceneColor(GL_RGBA8, GL_UNSIGNED_BYTE);
    if (!sceneComplete)
    {
        glDeleteFramebuffers(1, &m_sceneFramebuffer);
        m_sceneFramebuffer = 0;
        std::fprintf(stderr, "후처리 버퍼를 사용할 수 없어 기본 렌더링으로 전환합니다.\n");
    }
    m_msaaSamples = 0;
    if (m_sceneFramebuffer && m_style.antialiasing && m_style.resolution == WorldResolution::Native &&
        GLEW_VERSION_3_0)
    {
        GLint supported = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &supported);
        int samples = (std::min)(4, supported);
        if (samples >= 2)
        {
            if (!m_msaaFramebuffer)
            {
                glGenFramebuffers(1, &m_msaaFramebuffer);
                glGenRenderbuffers(1, &m_msaaColor);
                glGenRenderbuffers(1, &m_msaaDepth);
            }
            auto tryMsaa = [&](GLenum colorFmt) -> bool {
                glBindFramebuffer(GL_FRAMEBUFFER, m_msaaFramebuffer);
                glBindRenderbuffer(GL_RENDERBUFFER, m_msaaColor);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, colorFmt, m_renderWidth, m_renderHeight);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_msaaColor);
                glBindRenderbuffer(GL_RENDERBUFFER, m_msaaDepth);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, m_renderWidth,
                                                 m_renderHeight);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_msaaDepth);
                return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            };
            bool msaaOk = false;
            if (m_meshes->hdrColor)
            {
                msaaOk = tryMsaa(GL_RGBA16F);
                if (!msaaOk)
                {
                    m_meshes->hdrColor = false;
                    configureSceneColor(GL_RGBA8, GL_UNSIGNED_BYTE);
                    msaaOk = tryMsaa(GL_RGBA8);
                }
            }
            else
            {
                msaaOk = tryMsaa(GL_RGBA8);
            }
            if (msaaOk)
            {
                m_msaaSamples = samples;
            }
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
        }
    }
    // Build 4-level Kawase bloom pyramid matching the scene color format for crisp HDR glow.
    m_meshes->bloomReady = false;
    if (m_sceneFramebuffer && m_meshes->bloomDownProgram && m_meshes->bloomUpProgram &&
        m_style.resolution == WorldResolution::Native && m_renderWidth >= 32 && m_renderHeight >= 32)
    {
        bool ok = true;
        int bw = m_renderWidth, bh = m_renderHeight;
        const GLenum bFmt = m_meshes->hdrColor ? GL_RGBA16F : GL_RGBA8;
        const GLenum bType = m_meshes->hdrColor ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
        for (int i = 0; i < MeshData::kBloomMips; ++i)
        {
            bw = (std::max)(1, bw / 2);
            bh = (std::max)(1, bh / 2);
            if (!m_meshes->bloomTextures[i])
            {
                glGenTextures(1, &m_meshes->bloomTextures[i]);
            }
            if (!m_meshes->bloomFbos[i])
            {
                glGenFramebuffers(1, &m_meshes->bloomFbos[i]);
            }
            glBindTexture(GL_TEXTURE_2D, m_meshes->bloomTextures[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, bFmt, bw, bh, 0, GL_RGBA, bType, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, m_meshes->bloomFbos[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_meshes->bloomTextures[i], 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            {
                ok = false;
                break;
            }
            m_meshes->bloomWidths[i] = bw;
            m_meshes->bloomHeights[i] = bh;
        }
        m_meshes->bloomReady = ok;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_meshes->activeFbo = 0;
    glBindTexture(GL_TEXTURE_2D, 0);
}
void Renderer::SetPresentationViewport()
{
    const float aspect = m_viewportHeight > 0 ? float(m_viewportWidth) / float(m_viewportHeight) : 1.6f;
    if (aspect >= float(m_width) / float(m_height) - 1e-4f)
    {
        glViewport(0, 0, (std::max)(1, m_viewportWidth), (std::max)(1, m_viewportHeight));
        return;
    }
    float scale = (std::min)(m_viewportWidth / float(m_width), m_viewportHeight / float(m_height));
    int width = (std::max)(1, int(m_width * scale));
    int height = (std::max)(1, int(m_height * scale));
    glViewport((m_viewportWidth - width) / 2, (m_viewportHeight - height) / 2, width, height);
}
void Renderer::BeginScene(int width, int height)
{
    tutorial::Drawing::BeginWorldPromptFrame();
    width = (std::max)(1, width);
    height = (std::max)(1, height);
    m_meshes->statistics = {};
    m_meshes->pointLights.clear();
    m_meshes->projIsoY = tutorial::WorldCamera::IsoYScale();
    m_meshes->projIsoZ = tutorial::WorldCamera::IsoZScale();
    m_meshes->portraitMode = false;
    m_meshes->altitudeBlur = 0.f;
    m_meshes->altitudeFocusDepth = 0.f;
    m_viewportWidth = width;
    m_viewportHeight = height;
    if (m_assets && height > 0)
    {
        m_assets->SetTextRasterScale(float(height) / float(m_height));
    }
    if (HasPostProcessing() && width > 0 && height > 0)
    {
        const float aspect = float(width) / float(height);
        int baseW = width, baseH = height;
        if (aspect < float(m_width) / float(m_height) - 1e-4f)
        {
            const float scale = (std::min)(width / float(m_width), height / float(m_height));
            baseW = int(std::lround(m_width * scale));
            baseH = int(std::lround(m_height * scale));
        }
        int targetW = m_width / int(m_style.resolution);
        int targetH = m_height / int(m_style.resolution);
        if (m_style.resolution == WorldResolution::Native)
        {
            targetW = std::clamp(baseW, 640, 3840);
            targetH = std::clamp(baseH, 400, 2400);
        }
        else if (aspect >= float(m_width) / float(m_height) - 1e-4f)
        {
            targetH = m_height / int(m_style.resolution);
            targetW = (std::max)(targetW, int(std::lround(targetH * aspect)));
        }
        if (targetW != m_renderWidth || targetH != m_renderHeight)
        {
            renderqueue::Flush();
            m_renderWidth = targetW;
            m_renderHeight = targetH;
            CreatePostProcessing();
        }
    }
    if (HasPostProcessing())
    {
        const GLuint fbo = m_msaaSamples > 0 ? m_msaaFramebuffer : m_sceneFramebuffer;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        m_meshes->activeFbo = fbo;
        glViewport(0, 0, m_renderWidth, m_renderHeight);
    }
    else
    {
        m_meshes->activeFbo = 0;
        SetPresentationViewport();
    }
    if (m_msaaSamples > 0)
    {
        glEnable(GL_MULTISAMPLE); // Enabled before any world geometry is submitted.
    }
    else
    {
        glDisable(GL_MULTISAMPLE);
    }
    glClearColor(.02f, .04f, .07f, 1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}
int Renderer::GetAntialiasingSamples() const
{
    return m_msaaSamples;
}
void Renderer::ResolveScene()
{
    if (m_msaaSamples <= 0 || m_meshes->activeFbo != m_msaaFramebuffer || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_msaaFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_sceneFramebuffer);
    glBlitFramebuffer(0, 0, m_renderWidth, m_renderHeight, 0, 0, m_renderWidth, m_renderHeight,
                      GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_msaaFramebuffer);
    // Colour captures and the mine's depth-based darkness read the resolved single-sample surface.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFramebuffer);
}
void Renderer::EndScene(float seconds)
{
    renderqueue::Flush();
    ResolveScene();
    profiling::Scope timer(profiling::Timer::PostProcess);
    profiling::GpuScope gpuTimer(profiling::Timer::PostProcess);
    if (!HasPostProcessing())
    {
        return;
    }
    const bool useBloomPyramid =
        m_style.resolution == WorldResolution::Native && m_meshes->bloomReady && m_meshes->lighting.bloomIntensity > 0.001f;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    if (useBloomPyramid)
    {
        glDisable(GL_BLEND);
        glUseProgram(m_meshes->bloomDownProgram);
        glBindVertexArray(m_meshes->fullscreenVao);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(m_meshes->bloomDownUniforms.srcTex, 0);
        GLuint srcTex = m_sceneTexture;
        int srcW = m_renderWidth, srcH = m_renderHeight;
        for (int i = 0; i < MeshData::kBloomMips; ++i)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, m_meshes->bloomFbos[i]);
            glViewport(0, 0, m_meshes->bloomWidths[i], m_meshes->bloomHeights[i]);
            glBindTexture(GL_TEXTURE_2D, srcTex);
            glUniform2f(m_meshes->bloomDownUniforms.texel, 1.f / srcW, 1.f / srcH);
            glUniform1i(m_meshes->bloomDownUniforms.prefilter, i == 0 ? 1 : 0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            srcTex = m_meshes->bloomTextures[i];
            srcW = m_meshes->bloomWidths[i];
            srcH = m_meshes->bloomHeights[i];
        }
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(m_meshes->bloomUpProgram);
        glUniform1i(m_meshes->bloomUpUniforms.srcTex, 0);
        for (int i = MeshData::kBloomMips - 1; i > 0; --i)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, m_meshes->bloomFbos[i - 1]);
            glViewport(0, 0, m_meshes->bloomWidths[i - 1], m_meshes->bloomHeights[i - 1]);
            glBindTexture(GL_TEXTURE_2D, m_meshes->bloomTextures[i]);
            glUniform2f(m_meshes->bloomUpUniforms.texel, 1.f / m_meshes->bloomWidths[i],
                        1.f / m_meshes->bloomHeights[i]);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBindVertexArray(0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_meshes->activeFbo = 0;
    SetPresentationViewport();
    glClearColor(.01f, .015f, .025f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_BLEND);
    glUseProgram(m_postProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_sceneTexture);
    glUniform1i(m_meshes->postUniforms.scene, 0);
    if (m_meshes->postUniforms.sceneDepth >= 0 && m_sceneDepth)
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m_sceneDepth);
        glUniform1i(m_meshes->postUniforms.sceneDepth, 1);
    }
    if (m_meshes->postUniforms.bloomTex >= 0)
    {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, useBloomPyramid ? m_meshes->bloomTextures[0] : m_sceneTexture);
        glUniform1i(m_meshes->postUniforms.bloomTex, 2);
    }
    if (m_meshes->postUniforms.hasBloom >= 0)
    {
        glUniform1i(m_meshes->postUniforms.hasBloom, useBloomPyramid ? 1 : 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glUniform2f(m_meshes->postUniforms.texel, 1.f / m_renderWidth, 1.f / m_renderHeight);
    glUniform1f(m_meshes->postUniforms.clockTime, seconds);
    glUniform1i(m_meshes->postUniforms.pixelMode, m_style.resolution == WorldResolution::Native ? 0 : 1);
    if (m_meshes->postUniforms.exposure >= 0)
    {
        glUniform1f(m_meshes->postUniforms.exposure, m_meshes->lighting.exposure);
    }
    if (m_meshes->postUniforms.altitudeFx >= 0)
    {
        glUniform3f(m_meshes->postUniforms.altitudeFx, m_meshes->altitudeBlur, m_meshes->altitudeFocusDepth, 0.f);
    }
    if (m_meshes->postUniforms.atmosphereColor >= 0)
    {
        const auto &lt = m_meshes->lighting;
        glUniform4f(m_meshes->postUniforms.atmosphereColor, lt.atmosphereColor[0], lt.atmosphereColor[1],
                    lt.atmosphereColor[2], lt.atmosphereStrength);
    }
    if (m_meshes->postUniforms.colorGrade >= 0)
    {
        const auto &lt = m_meshes->lighting;
        glUniform3f(m_meshes->postUniforms.colorGrade, lt.colorGrade[0], lt.colorGrade[1], lt.colorGrade[2]);
    }
    if (m_meshes->postUniforms.postParams >= 0)
    {
        const auto &lt = m_meshes->lighting;
        glUniform4f(m_meshes->postUniforms.postParams, m_meshes->portraitMode ? 0.f : .88f, lt.bloomIntensity * .34f,
                    lt.saturation, 0.f);
    }
    glBindVertexArray(m_meshes->fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    profiling::Count(profiling::Counter::DrawCalls);
    profiling::Count(profiling::Counter::SubmittedVertices, 3);
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_BLEND);
}
void Renderer::DrawMaterial(const RenderPoint (&vertices)[4], SurfaceMaterial material)
{
    m_assets->DrawMaterial(vertices, material);
}
void Renderer::DrawGlow(float x, float y, float size)
{
    m_assets->DrawGlow(x, y, size);
}

void Renderer::DrawEffect(const RenderPoint (&vertices)[4], SurfaceEffect effect, float seconds)
{
    if (m_effectProgram)
    {
        renderqueue::Effect(m_effectProgram, static_cast<int>(effect), seconds);
    }
    else
    {
        if (effect != SurfaceEffect::JetExhaust)
        {
            renderqueue::Color(.12f, .4f, .5f, .4f);
        }
    }
    renderqueue::Begin(GL_QUADS);
    renderqueue::TexCoord(0, 0);
    renderqueue::Vertex(vertices[0].x, vertices[0].y, vertices[0].z);
    renderqueue::TexCoord(1, 0);
    renderqueue::Vertex(vertices[1].x, vertices[1].y, vertices[1].z);
    renderqueue::TexCoord(1, 1);
    renderqueue::Vertex(vertices[2].x, vertices[2].y, vertices[2].z);
    renderqueue::TexCoord(0, 1);
    renderqueue::Vertex(vertices[3].x, vertices[3].y, vertices[3].z);
    renderqueue::End();
    if (m_effectProgram)
    {
        renderqueue::Effect(0, 0, 0);
    }
}
bool Renderer::DrawWorldSurfaceEffect(const RenderPoint (&vertices)[4], SurfaceEffect effect, float seconds)
{
    if (!m_authoredSurfaceEffects || !m_assets)
    {
        return false;
    }
    const auto texture = effect == SurfaceEffect::WaterwayCurrent ? m_assets->WaterwayRipplesTexture()
                       : effect == SurfaceEffect::LossZoneShear ? m_assets->LossZoneDistortionTexture() : 0;
    if (!texture)
    {
        return false;
    }
    renderqueue::Depth(true, false);
    renderqueue::Texture(texture);
    DrawEffect(vertices, effect, seconds);
    renderqueue::Texture(0);
    renderqueue::Depth(false);
    return true;
}
bool Renderer::HasEncounterEffects() const
{
    return m_assets && m_assets->EncounterEffectsTexture() != 0;
}
void Renderer::DrawEncounterEffect(std::array<RenderPoint, 4> vertices, EncounterEffect effect,
                                   std::array<float, 4> tint)
{
    const auto texture = m_assets ? m_assets->EncounterEffectsTexture() : 0u;
    if (!texture || tint[3] <= 0 || DeferOverlay([=]() { DrawEncounterEffect(vertices, effect, tint); }))
        return;
    constexpr float atlasSize = 1024, pitch = 256, padding = 12, extent = 232;
    const int index = static_cast<int>(effect);
    const float u = (index % 4 * pitch + padding) / atlasSize;
    const float v = (index / 4 * pitch + padding) / atlasSize;
    constexpr float span = extent / atlasSize;
    constexpr float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    renderqueue::Depth(true, false);
    renderqueue::Texture(texture);
    renderqueue::Color(tint[0], tint[1], tint[2], tint[3]);
    renderqueue::Begin(GL_QUADS);
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        renderqueue::TexCoord(u + corners[i][0] * span, v + corners[i][1] * span);
        renderqueue::Vertex(vertices[i].x, vertices[i].y, vertices[i].z);
    }
    renderqueue::End();
    renderqueue::Texture(0);
    renderqueue::Depth(false);
}
void Renderer::DrawUtf8Text(float x, float y, const std::string &text, int size)
{
    m_assets->DrawUtf8Text(x, y, text, size);
}
void Renderer::DrawUiText(float x, float y, const std::string &text, int size, bool outlined)
{
    m_assets->DrawUtf8Text(x, y, text, size, outlined);
}
bool Renderer::DrawUiSprite(const std::string &name, float x, float y, float width, float height,
                            float fraction, bool nineSlice)
{
    return m_assets->DrawUiSprite(name, x, y, width, height, fraction, nineSlice);
}
size_t Renderer::UiSpriteCount() const
{
    return m_assets->UiSpriteCount();
}
unsigned int Renderer::PlanetAlbedoTexture(const std::string &planetId) const
{
    return m_assets ? m_assets->PlanetAlbedoTexture(planetId) : 0u;
}
unsigned int Renderer::GeneratedPlanetAlbedoTexture(const world::GeneratedPlanet &planet) const
{
    return m_assets ? m_assets->GeneratedPlanetAlbedoTexture(planet) : 0u;
}
unsigned int Renderer::PlanetCloudTexture(const std::string &planetId) const
{
    return m_assets ? m_assets->PlanetCloudTexture(planetId) : 0u;
}
unsigned int Renderer::PlanetRingTexture(const std::string &planetId) const
{
    return m_assets ? m_assets->PlanetRingTexture(planetId) : 0u;
}
unsigned int Renderer::SpaceNebulaTexture() const
{
    return m_assets ? m_assets->SpaceNebulaTexture() : 0u;
}
unsigned int Renderer::CloudCumulusTexture() const
{
    return m_assets ? m_assets->CloudCumulusTexture() : 0u;
}
unsigned int Renderer::CloudWispsTexture() const
{
    return m_assets ? m_assets->CloudWispsTexture() : 0u;
}
unsigned int Renderer::WaterwayRipplesTexture() const
{
    return m_assets ? m_assets->WaterwayRipplesTexture() : 0u;
}
unsigned int Renderer::LossZoneDistortionTexture() const
{
    return m_assets ? m_assets->LossZoneDistortionTexture() : 0u;
}
bool Renderer::DrawBackdropLayer(const std::string &name)
{
    return m_assets->DrawBackdropLayer(name, GetStyle().cartoon, GetRenderWidth(),
                                       tutorial::WorldCamera::LogicalWidth());
}

void Renderer::DrawSolidRect(float x, float y, float z, float size, float r, float g, float b, float a)
{
    // Preserve the old centered pixel-coordinate API.
    renderqueue::PushMatrix();
    renderqueue::LoadIdentity();
    renderqueue::Translate(m_width * .5f + x, m_height * .5f - y, 0);
    renderqueue::Color(r, g, b, a);
    renderqueue::Begin(GL_QUADS);
    renderqueue::Vertex(-size / 2, -size / 2, z);
    renderqueue::Vertex(size / 2, -size / 2, z);
    renderqueue::Vertex(size / 2, size / 2, z);
    renderqueue::Vertex(-size / 2, size / 2, z);
    renderqueue::End();
    renderqueue::PopMatrix();
}

namespace tutorial
{
GameRenderer &GameRenderer::Get()
{
    static GameRenderer owner;
    return owner;
}
Renderer &GameRenderer::Backend()
{
    return *renderer;
}

// ============================================================================
// GameRenderer::Initialize
// ============================================================================
void GameRenderer::Initialize()
{
    profiling::Initialize();
    profiling::Scope timer(profiling::Timer::ResourceInitialize);
    models::ModelLibrary::Get();
    renderer.reset(new Renderer(kCanvasWidth, kCanvasHeight));
}

void GameRenderer::Shutdown()
{
    Game::Get().StopSurface();
    monitoring::GameMonitor::Get().Shutdown();
    game::SceneManager::Reset();
    rendercache::Clear();
    renderqueue::Shutdown();
    renderer.reset();
    profiling::Shutdown();
}

void GameRenderer::Draw()
{
    if (!renderer)
    {
        return;
    }
    const auto &state = Game::Get().GetState();
    const char *scene = game::GameLevels::Mine().IsActive()      ? "mine"
                        : state.facilityInterior.Active()        ? "facility_interior"
                        : state.isInsideHome                     ? "interior"
                        : state.isInObservatory                  ? "observatory"
                        : game::GameLevels::Chapter().IsActive() ? "frontier"
                        : state.surfaceExploration               ? "planet_surface"
                        : state.isBikeMounted                    ? "overworld_bike"
                                                                 : "exterior";
    const auto &style = renderer->GetStyle();
    profiling::BeginFrame(scene,
                          {state.viewportWidth, state.viewportHeight, state.isPaused, state.mapVisible,
                           state.ui.screen != UiScreen::None, state.isBikeMounted, int(style.resolution),
                           renderer->GetAntialiasingSamples(), style.cartoon, style.antialiasing});
    renderqueue::BeginFrame();
    renderer->BeginScene(Game::Get().GetState().viewportWidth, Game::Get().GetState().viewportHeight);
    const float logicalW = WorldCamera::LogicalWidth();
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, logicalW, kCanvasHeight, 0, -65536, 65536);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    {
        profiling::Scope timer(profiling::Timer::Background);
        profiling::GpuScope gpuTimer(profiling::Timer::Background);
        if (game::GameLevels::Mine().IsActive())
        {
            Drawing::DrawRectangle(0, 0, logicalW, float(kCanvasHeight), ColorRGBA(0, 0, 0));
        }
        else if (Game::Get().GetState().surfaceExploration)
        {
            const auto *surf = Game::Get().Surface();
            const std::string_view pid = (surf && surf->Ready()) ? std::string_view(surf->Planet().id) : std::string_view{};
            ColorRGBA zenith{.035f, .078f, .125f}, horizon{.14f, .28f, .36f};
            if (pid == "nereus")
            {
                zenith = {.025f, .095f, .145f};
                horizon = {.12f, .36f, .44f};
            }
            else if (pid == "arka")
            {
                zenith = {.030f, .032f, .085f};
                horizon = {.14f, .16f, .32f};
            }
            else if (pid == "seira")
            {
                zenith = {.115f, .082f, .072f};
                horizon = {.38f, .26f, .20f};
            }
            else if (pid == "orren")
            {
                zenith = {.045f, .085f, .150f};
                horizon = {.22f, .34f, .46f};
            }
            constexpr int bands = 8;
            const float bandH = float(kCanvasHeight) / float(bands);
            for (int b = 0; b < bands; ++b)
            {
                const float t = (b + .5f) / float(bands);
                const ColorRGBA c{zenith.r + (horizon.r - zenith.r) * t,
                                  zenith.g + (horizon.g - zenith.g) * t,
                                  zenith.b + (horizon.b - zenith.b) * t, 1.f};
                Drawing::DrawRectangle(0, b * bandH, logicalW, bandH + 1.f, c);
            }
        }
        else
        {
            game::SceneManager::Get(game::SceneKind::Background).Draw();
        }
        renderqueue::Flush();
    }
    {
        profiling::Scope timer(profiling::Timer::World);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        profiling::GpuScope gpuTimer(profiling::Timer::World);
        game::SceneManager::Get(game::SceneManager::Current()).Draw();
        renderqueue::Flush();
    }
    renderer->EndScene(Game::Get().GetState().animationTimeSeconds);
    {
        profiling::Scope timer(profiling::Timer::Hud);
        profiling::GpuScope gpuTimer(profiling::Timer::Hud);
        if (game::GameLevels::Mine().IsActive())
        {
            static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
        }
        game::SceneManager::Get(game::SceneKind::Hud).Draw();
        renderqueue::Flush();
    }
    profiling::EndGpuFrame();
    {
        profiling::Scope timer(profiling::Timer::Present);
        platform::SwapBuffers();
    }
    profiling::EndFrame();
}
} // namespace tutorial
