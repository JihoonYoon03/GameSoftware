// Convert the project's GLB pack into immutable, GPU-ready geometry and 30 Hz skin palettes.
// Run from any directory: node tools/pack-resources.mjs [--check]
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import zlib from 'node:zlib';
import { fileURLToPath } from 'node:url';
import { roadPlanCatalog } from './road-plan-catalog.mjs';
import { buildInputHashes, maxAnimationClips, maxPackBytes, writeBuildSourceList } from './resource-pack-inputs.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const resources = path.join(root, 'Resource');
const output = path.join(resources, 'Runtime');
const checking = process.argv.includes('--check');
const auditingMaterials = process.argv.includes('--audit-materials');
const auditedMaterials = new Map();
const identity = () => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
function multiply(a, b) {
    const r = Array(16).fill(0);
    for (let c = 0; c < 4; ++c) for (let k = 0; k < 4; ++k)
        for (let row = 0; row < 4; ++row) r[c * 4 + row] += a[k * 4 + row] * b[c * 4 + k];
    return r;
}
function inverse(a) {
    const rows = Array.from({ length: 4 }, (_, r) => [...Array.from({ length: 4 }, (_, c) => a[c * 4 + r]),
        ...Array.from({ length: 4 }, (_, c) => Number(c === r))]);
    for (let c = 0; c < 4; ++c) {
        let pivot = c;
        for (let r = c + 1; r < 4; ++r) if (Math.abs(rows[r][c]) > Math.abs(rows[pivot][c])) pivot = r;
        if (Math.abs(rows[pivot][c]) < 1e-10) throw Error('Singular transform');
        [rows[c], rows[pivot]] = [rows[pivot], rows[c]];
        const divisor = rows[c][c];
        rows[c] = rows[c].map(v => v / divisor);
        for (let r = 0; r < 4; ++r) if (r !== c) {
            const factor = rows[r][c];
            rows[r] = rows[r].map((v, k) => v - factor * rows[c][k]);
        }
    }
    return Array.from({ length: 16 }, (_, n) => rows[n % 4][4 + Math.floor(n / 4)]);
}
function point(m, p, w = 1) {
    return [0, 1, 2].map(r => m[r] * p[0] + m[r + 4] * p[1] + m[r + 8] * p[2] + m[r + 12] * w);
}
function trs(t = [0, 0, 0], q = [0, 0, 0, 1], s = [1, 1, 1]) {
    const [x, y, z, w] = q, xx = x * x, yy = y * y, zz = z * z;
    return [(1 - 2 * (yy + zz)) * s[0], 2 * (x * y + z * w) * s[0], 2 * (x * z - y * w) * s[0], 0,
        2 * (x * y - z * w) * s[1], (1 - 2 * (xx + zz)) * s[1], 2 * (y * z + x * w) * s[1], 0,
        2 * (x * z + y * w) * s[2], 2 * (y * z - x * w) * s[2], (1 - 2 * (xx + yy)) * s[2], 0, ...t, 1];
}
function slerp(a, b, t) {
    let dot = a.reduce((sum, v, i) => sum + v * b[i], 0);
    if (dot < 0) { b = b.map(v => -v); dot = -dot; }
    let r;
    if (dot > .9995) r = a.map((v, i) => v + t * (b[i] - v));
    else {
        const angle = Math.acos(Math.min(1, dot));
        r = a.map((v, i) => (v * Math.sin((1 - t) * angle) + b[i] * Math.sin(t * angle)) / Math.sin(angle));
    }
    const length = Math.hypot(...r);
    return r.map(v => v / length);
}
const loaded = new Map(), inputs = new Map();
function load(relative) {
    if (loaded.has(relative)) return loaded.get(relative);
    const buffer = fs.readFileSync(path.join(resources, 'Export', relative + '.glb'));
    if (buffer.readUInt32LE(0) !== 0x46546c67 || buffer.readUInt32LE(4) !== 2 || buffer.readUInt32LE(8) !== buffer.length)
        throw Error('Invalid GLB: ' + relative);
    inputs.set(relative, crypto.createHash('sha256').update(buffer).digest('hex'));
    let json, binary;
    for (let offset = 12; offset < buffer.length;) {
        const length = buffer.readUInt32LE(offset), type = buffer.readUInt32LE(offset + 4);
        if (offset + 8 + length > buffer.length) throw Error('Invalid chunk');
        if (type === 0x4e4f534a) json = JSON.parse(buffer.subarray(offset + 8, offset + 8 + length).toString('utf8'));
        if (type === 0x004e4942) binary = buffer.subarray(offset + 8, offset + 8 + length);
        offset += 8 + length;
    }
    if (!json || !binary || json.extensionsRequired?.length) throw Error('Unsupported GLB: ' + relative);
    const data = { json, binary, relative, accessors: new Map(), images: new Map() };
    loaded.set(relative, data);
    return data;
}
function accessor(data, index) {
    if (data.accessors.has(index)) return data.accessors.get(index);
    const a = data.json.accessors[index], v = data.json.bufferViews[a.bufferView];
    if (!v || a.sparse || (v.buffer ?? 0) !== 0) throw Error('Unsupported accessor');
    const sizes = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 };
    const formats = { 5121: [1, 'readUInt8', 255], 5123: [2, 'readUInt16LE', 65535],
        5125: [4, 'readUInt32LE', 4294967295], 5126: [4, 'readFloatLE', 1] };
    const count = sizes[a.type], format = formats[a.componentType];
    if (!count || !format || a.count > 10_000_000) throw Error('Accessor format/limit');
    const start = (v.byteOffset ?? 0) + (a.byteOffset ?? 0), stride = v.byteStride ?? count * format[0];
    if (stride < count * format[0] || start + (a.count - 1) * stride + count * format[0] > (v.byteOffset ?? 0) + v.byteLength)
        throw Error('Accessor bounds');
    const result = Array.from({ length: a.count }, (_, i) => Array.from({ length: count }, (_, j) => {
        const number = data.binary[format[1]](start + i * stride + j * format[0]);
        if (!Number.isFinite(number)) throw Error('Nonfinite accessor');
        return a.normalized ? number / format[2] : number;
    }));
    data.accessors.set(index, result);
    return result;
}
function globals(data, overrides = new Map()) {
    const result = [], parents = new Map();
    data.json.nodes.forEach((n, i) => (n.children ?? []).forEach(c => parents.set(c, i)));
    const active = new Set();
    function visit(i) {
        if (result[i]) return result[i];
        if (active.has(i)) throw Error('Cyclic nodes');
        active.add(i);
        const n = { ...data.json.nodes[i], ...overrides.get(i) };
        const local = overrides.has(i) || !n.matrix ? trs(n.translation, n.rotation, n.scale) : n.matrix;
        result[i] = parents.has(i) ? multiply(visit(parents.get(i)), local) : local;
        active.delete(i);
        return result[i];
    }
    data.json.nodes.forEach((_, i) => visit(i));
    return result;
}
function sampleOverrides(data, animation, time) {
    const result = new Map();
    for (const channel of animation?.channels ?? []) {
        const sampler = animation.samplers[channel.sampler], times = accessor(data, sampler.input).map(v => v[0]);
        const values = accessor(data, sampler.output), mode = sampler.interpolation ?? 'LINEAR';
        if (!['LINEAR', 'STEP'].includes(mode) || channel.target.path === 'weights') throw Error('Unsupported animation');
        let b = times.findIndex(t => t >= time); if (b < 0) b = times.length - 1;
        const a = Math.max(0, b - 1), t = a === b || mode === 'STEP' ? 0 : Math.max(0, Math.min(1, (time - times[a]) / (times[b] - times[a])));
        const value = channel.target.path === 'rotation' ? slerp(values[a], values[b], t)
            : values[a].map((v, i) => v + (values[b][i] - v) * t);
        if (!result.has(channel.target.node)) result.set(channel.target.node, {});
        result.get(channel.target.node)[channel.target.path] = value;
    }
    return result;
}
// Read the pack's RGB/RGBA PNGs without introducing a runtime image dependency.
function png(bytes) {
    if (bytes.subarray(0, 8).toString('hex') !== '89504e470d0a1a0a') throw Error('PNG required');
    let width, height, channels; const chunks = [];
    for (let p = 8; p < bytes.length;) {
        const length = bytes.readUInt32BE(p), type = bytes.toString('ascii', p + 4, p + 8), b = bytes.subarray(p + 8, p + 8 + length);
        if (type === 'IHDR') {
            width = b.readUInt32BE(0); height = b.readUInt32BE(4); channels = b[9] === 6 ? 4 : b[9] === 2 ? 3 : 0;
            if (b[8] !== 8 || !channels || b[12] !== 0 || width * height > 4096 * 4096) throw Error('PNG format');
        }
        if (type === 'IDAT') chunks.push(b);
        p += length + 12;
    }
    const raw = zlib.inflateSync(Buffer.concat(chunks)), pixels = Buffer.alloc(width * height * channels), stride = width * channels;
    if (raw.length !== height * (stride + 1)) throw Error('PNG size');
    function paeth(a, b, c) { const p = a + b - c, x = Math.abs(p - a), y = Math.abs(p - b), z = Math.abs(p - c); return x <= y && x <= z ? a : y <= z ? b : c; }
    for (let y = 0; y < height; ++y) {
        const filter = raw[y * (stride + 1)];
        if (filter > 4) throw Error('PNG filter');
        for (let x = 0; x < stride; ++x) {
            const a = x >= channels ? pixels[y * stride + x - channels] : 0, b = y ? pixels[(y - 1) * stride + x] : 0;
            const c = y && x >= channels ? pixels[(y - 1) * stride + x - channels] : 0;
            pixels[y * stride + x] = raw[y * (stride + 1) + 1 + x] + [0, a, b, (a + b) >> 1, paeth(a, b, c)][filter];
        }
    }
    return { width, height, channels, pixels };
}
const externalPngCache = new Map(), textureInputs = new Map(), materialLayers = new Map();
const materialTextureSize = 256;
function textureImage(data, texture) {
    const index = data.json.textures[texture].source;
    if (!data.images.has(index)) {
        const image = data.json.images[index];
        let bytes;
        if (image.uri && !image.uri.startsWith('data:')) {
            const file = path.resolve(path.dirname(path.join(resources, 'Export', data.relative + '.glb')), decodeURIComponent(image.uri));
            const relative = path.relative(resources, file).split(path.sep).join('/');
            if (!relative.startsWith('Export/')) throw Error('Texture must be within the resource exports: ' + relative);
            if (!externalPngCache.has(file)) {
                bytes = fs.readFileSync(file);
                textureInputs.set(relative, crypto.createHash('sha256').update(bytes).digest('hex'));
                externalPngCache.set(file, { key: textureInputs.get(relative), image: png(bytes) });
            }
            data.images.set(index, externalPngCache.get(file));
        } else {
            const view = data.json.bufferViews[image.bufferView];
            if (image.uri?.startsWith('data:image/png;base64,')) bytes = Buffer.from(image.uri.split(',')[1], 'base64');
            else {
                if (!view || image.mimeType !== 'image/png') throw Error('Embedded PNG required: ' + data.relative);
                bytes = data.binary.subarray(view.byteOffset ?? 0, (view.byteOffset ?? 0) + view.byteLength);
            }
            data.images.set(index, { key: crypto.createHash('sha256').update(bytes).digest('hex'), image: png(bytes) });
        }
    }
    return data.images.get(index);
}
function externalTexture(relative) {
    const file = path.join(resources, relative);
    if (!externalPngCache.has(file)) {
        const bytes = fs.readFileSync(file);
        textureInputs.set(relative, crypto.createHash('sha256').update(bytes).digest('hex'));
        externalPngCache.set(file, { key: textureInputs.get(relative), image: png(bytes) });
    }
    return externalPngCache.get(file);
}
const cleanGroundTextureOverrides = [
    [/^(Road[ _]Basalt)$/i, 'Export/Textures/Road_Basalt'],
    [/^(Concrete Paving|Cast Curb|Habitat_Concrete)$/i, 'Export/Textures/Habitat_Concrete'],
    [/^Habitat_Panels$/i, 'Export/Textures/Habitat_Panels'],
    [/^(Rock_Mine)$/i, 'Export/Textures/Rock_Mine'],
    [/^(Dryland Planting|Terrain_AlienGrass)$/i, 'Export/Textures/Terrain_AlienGrass'],
    [/^Terrain_Dunes$/i, 'Export/Textures/Terrain_Dunes'],
    [/^Terrain_Regolith$/i, 'Export/Textures/Terrain_Regolith'],
    [/^(Ruin_Obsidian)$/i, 'Export/Textures/Ruin_Obsidian'],
];
const surfaceBindings = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/runtime_material_bindings.json'), 'utf8'));
if (surfaceBindings.schema !== 'runtime_material_bindings_v1' ||
    surfaceBindings.texture_root !== 'Export/Textures/RuntimeSurfaces') throw Error('Invalid runtime material bindings');
const sharedSurfaceByName = new Map();
for (const [family, names] of Object.entries(surfaceBindings.families)) {
    if (!/^[A-Za-z][A-Za-z0-9]+$/.test(family)) throw Error('Invalid shared material family: ' + family);
    for (const name of names) {
        if (sharedSurfaceByName.has(name)) throw Error('Duplicate material binding: ' + name);
        sharedSurfaceByName.set(name, `${surfaceBindings.texture_root}/${family}`);
    }
}
function cleanTextureSetForMaterial(materialName) {
    for (const [pattern, prefix] of cleanGroundTextureOverrides) {
        if (pattern.test(materialName)) return prefix;
    }
    return null;
}
function textureLayer(data, albedoInfo, normalInfo, ormInfo, occlusionInfo, detailScale, materialName = '') {
    const cleanPrefix = cleanTextureSetForMaterial(materialName);
    const sharedPrefix = sharedSurfaceByName.get(materialName);
    const loadMap = (info, channel) => cleanPrefix ? externalTexture(cleanPrefix + '_' + channel + '.png')
        : info ? textureImage(data, info.index)
        : sharedPrefix ? externalTexture(sharedPrefix + '_' + channel + '.png') : null;
    const albedo = loadMap(albedoInfo, 'BaseColor');
    const normal = loadMap(normalInfo, 'Normal');
    const orm = loadMap(ormInfo, 'ORM');
    const occlusion = cleanPrefix ? orm : loadMap(occlusionInfo, 'ORM');
    const normalScale = (normalInfo?.scale ?? 1) * detailScale;
    const occlusionStrength = occlusion ? occlusionInfo?.strength ?? 1 : 0;
    const maps = [albedo, normal, orm, occlusion].map(map => map?.key ?? '');
    const key = [...maps, normalScale, occlusionStrength, detailScale].join('/');
    if (!materialLayers.has(key)) {
        if (materialLayers.size >= 127) throw Error('Authored material texture layer budget exceeded');
        materialLayers.set(key, { index: materialLayers.size, albedo, normal, orm, occlusion, normalScale, occlusionStrength, detailScale });
    }
    return materialLayers.get(key);
}
function texturePixels(source, fallback) {
    const out = Buffer.alloc(materialTextureSize ** 2 * 4);
    if (!source) return out.fill(Buffer.from(fallback));
    const { width, height, channels, pixels } = source.image;
    const scaleX = width / materialTextureSize;
    const scaleY = height / materialTextureSize;
    for (let y = 0; y < materialTextureSize; ++y) {
        const y0 = Math.floor(y * scaleY);
        const y1 = Math.max(y0 + 1, Math.min(height, Math.ceil((y + 1) * scaleY)));
        for (let x = 0; x < materialTextureSize; ++x) {
            const x0 = Math.floor(x * scaleX);
            const x1 = Math.max(x0 + 1, Math.min(width, Math.ceil((x + 1) * scaleX)));
            let r = 0, g = 0, b = 0, a = 0, count = 0;
            for (let sy = y0; sy < y1; ++sy) {
                const row = sy * width;
                for (let sx = x0; sx < x1; ++sx) {
                    const src = (row + sx) * channels;
                    r += pixels[src];
                    g += pixels[src + 1];
                    b += pixels[src + 2];
                    a += channels === 4 ? pixels[src + 3] : 255;
                    ++count;
                }
            }
            const dst = (y * materialTextureSize + x) * 4;
            out[dst] = Math.round(r / count);
            out[dst + 1] = Math.round(g / count);
            out[dst + 2] = Math.round(b / count);
            out[dst + 3] = Math.round(a / count);
        }
    }
    return out;
}
function mapUv(data, primitive, info) {
    const transform = info?.extensions?.KHR_texture_transform;
    const coord = transform?.texCoord ?? info?.texCoord ?? 0;
    const input = primitive.attributes['TEXCOORD_' + coord];
    if (input === undefined) return null;
    const uv = accessor(data, input);
    if (!transform) return uv;
    const [sx, sy] = transform.scale ?? [1, 1];
    const [ox, oy] = transform.offset ?? [0, 0];
    const c = Math.cos(transform.rotation ?? 0), s = Math.sin(transform.rotation ?? 0);
    return uv.map(([x,y]) => [ox + c*x*sx - s*y*sy, oy + s*x*sx + c*y*sy]);
}
function uvArea([a, b, c]) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}
const characterScale = 1.8 / (2 * 1.26);
function isHumanKind(kind) {
    return kind === 'human' || kind === 'mixamo_part' || kind === 'mixamo_socket';
}
function basis(kind) {
    const human = isHumanKind(kind);
    const s = human ? .5 / characterScale : .5;
    return human || kind === 'creature'
        ? [0, s, 0, 0, 0, 0, s, 0, s, 0, 0, 0, 0, 0, 0, 1]
        : [s, 0, 0, 0, 0, 0, s, 0, 0, -s, 0, 0, 0, 0, 0, 1];
}
function bounds(vertices) {
    return [0, 1].map(which => [0, 1, 2].map(axis => vertices.reduce((v, p) => which ? Math.max(v, p[axis]) : Math.min(v, p[axis]), which ? -Infinity : Infinity)));
}
const assets = [];
const animationSamples = new Map();
const animationRigs = new Map();
const aimBlendSpace = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/aim_locomotion_blending.json')));
function convert(name, relative, kind = 'prop', options = {}) {
    const template = load(relative), skin = template.json.skins?.[0], jointNames = skin?.joints.map(i => template.json.nodes[i].name) ?? ['root'];
    if (jointNames.length >= 72) throw Error('Skin palette exceeds 71 joints: ' + relative);
    const vertices = [], c = basis(kind);
    if (options.reflectY)
        for (let col = 0; col < 4; ++col) c[col * 4 + 1] *= -1;
    let invC = inverse(c);
    const attachments = { 'engine.L': [], 'engine.R': [], nose: [] };
    const engineSurfaces = { 'engine.L': [], 'engine.R': [] };
    if (kind === 'human' && JSON.stringify(jointNames) !== JSON.stringify(load('Characters/Player_Explorer').json.skins[0].joints.map(i => load('Characters/Player_Explorer').json.nodes[i].name)))
        throw Error('HUMAN_7H palette order changed');
    const meshData = options.meshSource ? load(options.meshSource) : template;
    const authoredLods = options.lods?.map(relative => ({ data: load(relative), vertices: [] }));
    const components = options.components ?? [{ data: meshData }, ...(authoredLods ?? [])];
    const keepParts = name.startsWith('character/') || name.startsWith('modular/');
    for (const [partIndex, { data, vertices: output = vertices, offset = [0, 0, 0], skinOverride }] of components.entries()) {
        const world = globals(data), scene = data.json.scenes[data.json.scene ?? 0];
        const visible = new Set();
        function visit(i) { visible.add(i); (data.json.nodes[i].children ?? []).forEach(visit); }
        scene.nodes.forEach(visit);
        for (const i of visible) {
            const node = data.json.nodes[i]; if (node.mesh === undefined) continue;
            const nodeSkin = node.skin === undefined ? null : data.json.skins[node.skin];
            const remap = nodeSkin?.joints.map(index => {
                const j = jointNames.indexOf(data.json.nodes[index].name); if (j < 0) throw Error('Joint mismatch'); return j;
            });
            const nodeName = node.extras?.asset_id ?? node.name;
            if (options.excludeNodes?.some(sub => (node.name ?? '').includes(sub))) continue;
            for (const primitive of data.json.meshes[node.mesh].primitives) {
                if ((primitive.mode ?? 4) !== 4) throw Error('Triangles required');
                const positions = accessor(data, primitive.attributes.POSITION), normals = accessor(data, primitive.attributes.NORMAL);
                const joints = primitive.attributes.JOINTS_0 === undefined ? null : accessor(data, primitive.attributes.JOINTS_0);
                const weights = primitive.attributes.WEIGHTS_0 === undefined ? null : accessor(data, primitive.attributes.WEIGHTS_0);
                const material = data.json.materials?.[primitive.material] ?? {}, materialName = material.name ?? '', pbr = material.pbrMetallicRoughness ?? {};
                const albedo = pbr.baseColorTexture;
                const normal = material.normalTexture, orm = pbr.metallicRoughnessTexture;
                const primary = albedo ?? normal ?? orm;
                const uv = mapUv(data, primitive, primary);
                const uvContract = info => JSON.stringify([info.texCoord ?? 0, info.extensions?.KHR_texture_transform ?? null]);
                const compatible = info => info && uvContract(info) === uvContract(primary) ? info : null;
                const shared = cleanTextureSetForMaterial(materialName) ?? sharedSurfaceByName.get(materialName);
                const mineralGround = /^(Rock_Mine|Road[ _]Basalt|Concrete Paving|Cast Curb)$/.test(materialName);
                const layer = (uv && (primary || shared)) ? textureLayer(data, albedo, compatible(normal), compatible(orm),
                    compatible(material.occlusionTexture), mineralGround ? .75 : 1, materialName) : null;
                let report;
                if (auditingMaterials) {
                    const part = data.json.meshes[node.mesh].primitives.indexOf(primitive);
                    const id = `${data.relative}#${node.mesh}:${part}`;
                    report = auditedMaterials.get(id);
                    if (!report) {
                        report = { source: data.relative, mesh: node.mesh, part, material: primitive.material,
                            materialName, node: nodeName, uv: Boolean(mapUv(data, primitive, primary)),
                            albedo: Boolean(albedo), normal: Boolean(compatible(normal)), orm: Boolean(compatible(orm)),
                            ao: Boolean(compatible(material.occlusionTexture)), shared,
                            mapped: !!(layer?.albedo && layer.normal && layer.orm && layer.occlusion),
                            collapsed: 0,
                            unlit: Boolean(material.extensions?.KHR_materials_unlit), models: [] };
                        auditedMaterials.set(id, report);
                    }
                    if (!report.models.includes(name)) report.models.push(name);
                }
                const planarTile = name === 'ground/mine' && materialName === 'Rock_Mine';
                const isVehicleOrAircraft = kind === 'vehicle' || kind === 'aircraft' || name.startsWith('boarding/');
                const base = [...(pbr.baseColorFactor ?? [1, 1, 1, 1])];
                // Preserve the established brightness of the dark road surfaces when the
                // generic metallic shader finish gives way to their matte PBR textures.
                const baseColorScale = !albedo && shared ? surfaceBindings.base_color_scales[materialName] : null;
                if (baseColorScale) {
                    for (let channel = 0; channel < 3; ++channel)
                        base[channel] = Math.min(1, base[channel] * baseColorScale[channel]);
                }
                if (skinOverride && /Skin/.test(materialName)) base.splice(0, 4, ...skinOverride);
                const isGlass = /Glass|Glazing/i.test(materialName);
                const hasEmissiveTex = Boolean(material.emissiveTexture);
                let palette = !isGlass && (/Glow|Emission|Emissive|_lens$/i.test(materialName)
                    || (!hasEmissiveTex && material.emissiveFactor?.some(x => x > 0))) ? 3
                    : options.tintable === false ? 0
                    : /Cloth|Vehicle_|Hair|Colony_coachwork|Colony_fleet_|Colony_pod_paint/i.test(materialName) ? 1
                    : /Accent|Trim/i.test(materialName) ? 2 : 0;
                if (options.neutralEmission && palette === 3) base.splice(0, 4, 1, 1, 1, 1);
                if (options.signalState !== undefined && /StopGlyph|WaitGlyph|GoGlyph/.test(nodeName)) {
                    const active = ['StopGlyph', 'WaitGlyph', 'GoGlyph'][options.signalState];
                    const colors = [[1, .12, .16, 1], [1, .65, .1, 1], [.15, 1, .8, 1]];
                    base.splice(0, 4, ...(nodeName.includes(active) ? colors[options.signalState] : [.025, .045, .055, 1]));
                    palette = nodeName.includes(active) ? 3 : 0;
                }
                if (options.signalAspects && /Emissive/.test(materialName)) {
                    const aspect = nodeName.split('__').at(-1);
                    if (options.signalAspects.includes(aspect)) {
                        palette = 3;
                    } else {
                        palette = 0;
                        base.splice(0, 4, .024, .035, .042, 1);
                    }
                }
                const surfaceMap = { default: 0, fabric: 1, metal: 2, glass: 3, emissive: 4, rubber: 5, stone: 6, skin: 7 };
                const inferredMatteCloth = (pbr.metallicFactor ?? 1) <= 0.15 && (pbr.roughnessFactor ?? 0.5) >= 0.70;
                const surface = palette === 3 ? 4
                    : (kind === 'mixamo_part' || kind === 'mixamo_socket') && options.defaultSurface !== undefined
                        ? (surfaceMap[options.defaultSurface] ?? 2)
                    : /Skin/i.test(materialName) ? 7
                    : isGlass ? (isVehicleOrAircraft ? 13 : 3)
                    : /Cloth|Fabric|Hair/i.test(materialName) ? 1 : /Rubber|Road Basalt/i.test(materialName) ? 5
                    : /Concrete Paving|Cast Curb/i.test(materialName) ? 0
                    : /Rock|Soil|Grass|Terrain_Sand|Mine/i.test(materialName) ? 6
                    : options.defaultSurface !== undefined ? (surfaceMap[options.defaultSurface] ?? 2)
                    : (kind === 'mixamo_part' && inferredMatteCloth) ? 1 : 2;
                const visibility = /Weapon_CoilPistol/.test(nodeName) ? 1
                    : /^Body_Upper/i.test(nodeName) || /Hair/.test(nodeName) ? 2
                    : /^Body_Lower/i.test(nodeName) ? 3
                    : /^Body_Head/i.test(nodeName) ? 4 : 0;
                const transform = nodeSkin ? identity() : world[i];
                const normalMatrix = inverse(multiply(c, transform));
                const slotName = (node.name ?? '') + ' ' + (nodeName ?? '');
                const slot = /(?:Engine_.*_L|engine\.L)(?:\.\d+)?(?:\s|$)/i.test(slotName) ? 'engine.L'
                    : /(?:Engine_.*_R|engine\.R)(?:\.\d+)?(?:\s|$)/i.test(slotName) ? 'engine.R'
                    : /(?:Nose_|^nose(?:\.\d+)?(?:\s|$))/i.test(slotName) ? 'nose' : null;
                const rawIndices = accessor(data, primitive.indices);
                // Copy before flipping triangle winding so shared cached GLBs (e.g. signal_gantry_4aspect variants) are never mutated in place.
                const indices = options.reflectY ? rawIndices.slice() : rawIndices;
                if (options.reflectY) {
                    for (let k = 0; k < indices.length; k += 3)
                        [indices[k + 1], indices[k + 2]] = [indices[k + 2], indices[k + 1]];
                }
                for (let k = 0; k < indices.length; k += 3) {
                    if (report && uv) {
                        const triangleUv = [0, 1, 2].map(j => uv[indices[k + j][0]]);
                        if (!triangleUv.flat().every(Number.isFinite))
                            throw Error(`Nonfinite UV: ${data.relative} / ${nodeName}`);
                        if (Math.abs(uvArea(triangleUv)) < 1.e-10) ++report.collapsed;
                    }
                    if (options.excludeTri) {
                        const s0 = point(transform, positions[indices[k][0]]);
                        const s1 = point(transform, positions[indices[k + 1][0]]);
                        const s2 = point(transform, positions[indices[k + 2][0]]);
                        const centroid = [(s0[0] + s1[0] + s2[0]) / 3, (s0[1] + s1[1] + s2[1]) / 3, (s0[2] + s1[2] + s2[2]) / 3];
                        if (options.excludeTri(node.name ?? '', materialName, centroid)) continue;
                    }
                    for (let corner = 0; corner < 3; ++corner) {
                        const [index] = indices[k + corner];
                        const source = point(transform, positions[index]);
                        const rawPos = point(c, source.map((v, axis) => v + offset[axis]));
                        const pos = options.vertexScale
                            ? [rawPos[0] * options.vertexScale[0], rawPos[1] * options.vertexScale[1], rawPos[2] * options.vertexScale[2]]
                            : rawPos;
                        if (partIndex === 0 && (kind === 'vehicle' || kind === 'aircraft')) {
                            if (slot && palette === 3) attachments[slot].push(pos);
                            if (slot && slot !== 'nose') engineSurfaces[slot].push(pos);
                        }
                        const n = [0, 1, 2].map(r => normals[index].reduce((sum, v, axis) => sum + normalMatrix[r * 4 + axis] * v, 0));
                        const length = Math.hypot(...n); if (length < 1e-10) throw Error('Zero normal');
                        let js = joints && remap ? joints[index].map(j => remap[j]) : [31, 31, 31, 31];
                        let ws = weights && remap ? weights[index] : [1, 0, 0, 0];
                        const total = ws.reduce((a, b) => a + b, 0); if (total < .99 || total > 1.01) throw Error('Skin weights');
                        const uvCoord = planarTile && n[2] > length * .8 ? [pos[0], -pos[1]] : uv ? uv[index] : [0, 0];
                        const uvFlag = uv ? 1 + ((layer?.index ?? -1) + 1) * 2 : 0;
                        output.push([...pos, ...n.map(v => v / length), ...base, palette, visibility, surface,
                            ...js, ...ws.map(v => v / total), uvCoord[0], uvCoord[1], uvFlag, keepParts ? partIndex : 0]);
                    }
                }
            }
        }
    }
    if (options.trimLength) {
        // Trim only a final straight segment; never stretch lane widths, markings or curved modules.
        let triangles = vertices.slice();
        for (const sign of [-1, 1]) {
            const clipped = [];
            for (let i = 0; i < triangles.length; i += 3) {
                const input = triangles.slice(i, i + 3), polygon = [];
                for (let edge = 0; edge < input.length; ++edge) {
                    const a = input[edge], b = input[(edge + 1) % input.length];
                    const da = options.trimLength / 2 - sign * a[0], db = options.trimLength / 2 - sign * b[0];
                    if (da >= 0) polygon.push(a);
                    if ((da >= 0) !== (db >= 0)) {
                        const t = da / (da - db);
                        const v = a.map((value, axis) =>
                            (axis >= 10 && axis <= 16) || axis >= 23 ? value : value + (b[axis] - value) * t);
                        const normal = Math.hypot(...v.slice(3, 6));
                        for (let axis = 3; axis < 6; ++axis) v[axis] /= normal;
                        polygon.push(v);
                    }
                }
                for (let j = 1; j + 1 < polygon.length; ++j) clipped.push(polygon[0], polygon[j], polygon[j + 1]);
            }
            triangles = clipped;
        }
        vertices.splice(0, vertices.length, ...triangles);
    }
    let [lo, hi] = bounds(vertices), physical = hi.map((v, i) => (v - lo[i]) * (isHumanKind(kind) ? characterScale : 1));
    if (options.footprint) {
        physical[0] = options.footprint[0];
        physical[1] = options.footprint[1];
    }
    if (kind === 'vehicle') {
        const ground = lo[2];
        for (const v of vertices) v[2] -= ground;
        for (const list of Object.values(attachments)) for (const v of list) v[2] -= ground;
        for (const list of Object.values(engineSurfaces)) for (const v of list) v[2] -= ground;
        c[14] -= ground; invC = inverse(c);
        [lo, hi] = bounds(vertices);
    }
    if (options.normalize) {
        const divisor = [hi[0] - lo[0], hi[1] - lo[1], options.height ? options.height * .5 : hi[2] - lo[2]];
        for (const v of vertices) {
            for (let axis = 0; axis < 3; ++axis) v[axis] = (v[axis] - lo[axis]) / Math.max(divisor[axis], 1e-5);
            const length = Math.hypot(...v.slice(3, 6).map((n, i) => n * divisor[i]));
            for (let axis = 0; axis < 3; ++axis) v[3 + axis] *= divisor[axis] / length;
        }
        [lo, hi] = bounds(vertices);
    }
    if (name.startsWith('ground/')) {
        // Actors and collision use z=0: retain imported top faces, not a normalized thick slab.
        const top = [];
        for (let i = 0; i < vertices.length; i += 3) if (vertices[i][5] + vertices[i + 1][5] + vertices[i + 2][5] > 1.5) {
            for (let j = 0; j < 3; ++j) {
                const v = vertices[i + j]; v[2] = 0; v[3] = 0; v[4] = 0; v[5] = 1; top.push(v);
            }
        }
        vertices.splice(0, vertices.length, ...top);
        [lo, hi] = bounds(vertices);
    }
    const sockets = Array.from({ length: 6 }, () => [0, 0, 0]);
    for (const [index, name] of ['muzzle', 'resonance_core', 'lift_core'].entries()) {
        const socket = options.modelSockets?.[name];
        if (options.modelSockets) sockets[3][index] = jointNames.indexOf(socket?.bone);
        if (socket) sockets[index] = socket.model_bind_xyz_m.map(value => value * .5);
    }
    const baseWorld = globals(template);
    const socketNode = name => template.json.nodes.findIndex(n => n.name === name);
    function socket(name, world = baseWorld) { const n = socketNode(name); return n < 0 ? [0, 0, 0] : point(c, point(world[n], [0, 0, 0])); }
    if (kind === 'vehicle' || kind === 'aircraft') {
        // Engine and lamp geometry determines attachment points, not guessed sprite coordinates.
        for (let side = 0; side < 2; ++side) {
            const slot = side ? 'engine.R' : 'engine.L';
            // Refined metal exhausts may have no emissive faces. Keep the socket on the actual rear port.
            let engine = attachments[slot];
            if (!engine.length) {
                const surface = engineSurfaces[slot];
                const rear = Math.min(...surface.map(p => p[0]));
                engine = surface.filter(p => p[0] <= rear + .0001);
            }
            if (!engine.length) throw Error('Missing engine geometry: ' + name);
            sockets[side] = [Math.min(...engine.map(p => p[0])) - .005,
                ...[1, 2].map(axis => engine.reduce((sum, p) => sum + p[axis], 0) / engine.length)];
            if (kind === 'aircraft') continue;
            const lamp = attachments.nose.filter(p => side ? p[1] < 0 : p[1] >= 0);
            if (!lamp.length) throw Error('Missing nose lamp geometry: ' + name);
            sockets[side + 2] = [Math.max(...lamp.map(p => p[0])) + .005,
                ...[1, 2].map(axis => lamp.reduce((sum, p) => sum + p[axis], 0) / lamp.length)];
        }
        sockets[4] = socket('driver_socket');
        if (kind === 'aircraft') sockets[5] = ['engine.L', 'engine.R'].map(n => jointNames.indexOf(n)).concat(0);
    }
    // The same source rig is used by both body profiles and all hair/outfit variants.
    // Geometry fitting never changes these palettes; sample a source/basis only once.
    const mixamoBanks = kind === 'mixamo_part' ? (options.animationBanks ?? []) : [];
    const animationKey = kind === 'mixamo_part'
        ? JSON.stringify(['mixamo', jointNames, mixamoBanks, c])
        : JSON.stringify([relative, kind, c]);
    if (skin && !animationRigs.has(animationKey)) {
        const nodeParents = new Map();
        template.json.nodes.forEach((n, i) => (n.children ?? []).forEach(child => nodeParents.set(child, i)));
        const inverseBinds = accessor(template, skin.inverseBindMatrices);
        const parents = skin.joints.map(node => {
            let parent = nodeParents.get(node);
            while (parent !== undefined && !skin.joints.includes(parent)) parent = nodeParents.get(parent);
            return parent === undefined ? -1 : skin.joints.indexOf(parent);
        });
        const bind = inverseBinds.map(m => multiply(c, multiply(inverse(m), invC)));
        const human = kind === 'human';
        const findFootBone = side => {
            const legacy = jointNames.indexOf('foot.' + side);
            if (legacy >= 0) return legacy;
            const mixamoName = side === 'L' ? 'LeftFoot' : 'RightFoot';
            return jointNames.findIndex(n => n === mixamoName || n === 'mixamorig:' + mixamoName || n === 'mixamorig_' + mixamoName);
        };
        const soles = human ? Object.entries(aimBlendSpace.blend_floor_correction.sole_bind_points).flatMap(([side, points]) => {
            const bone = findFootBone(side);
            return bone >= 0 ? points.map(p => ({ bone, point: point(c, [p[0], p[2], -p[1]]) })) : [];
        }) : [];
        animationRigs.set(animationKey, { parents, bind, names: jointNames,
            samples: human ? aimBlendSpace.samples : [], triangles: human ? aimBlendSpace.triangles : [], soles });
    }
    let clips = animationSamples.get(animationKey);
    if (!clips) {
        clips = [];
        if (skin && kind === 'mixamo_part') {
            for (const bankRel of mixamoBanks) {
                const bankData = load(bankRel);
                const bankSkin = bankData.json.skins?.[0];
                if (!bankSkin) throw Error('Shared Mixamo animation bank missing skin: ' + bankRel);
                const bankJoints = bankSkin.joints.map(i => bankData.json.nodes[i].name);
                if (JSON.stringify(bankJoints) !== JSON.stringify(jointNames))
                    throw Error('Mixamo animation bank skeleton mismatch: ' + bankRel);
                const bankInvBinds = accessor(bankData, bankSkin.inverseBindMatrices);
                const bankMuzzleNode = bankData.json.nodes.findIndex(n => /muzzle/i.test(n.name));
                for (const clip of bankData.json.animations ?? []) {
                    if (clips.some(existing => existing.name === clip.name))
                        throw Error('Duplicate shared Mixamo clip: ' + clip.name);
                    const duration = Math.max(1 / 30, ...((clip.samplers ?? []).map(s => accessor(bankData, s.input).at(-1)[0])));
                    const frames = Math.max(2, Math.round(duration * 30) + 1), matrices = [], muzzles = [];
                    for (let frame = 0; frame < frames; ++frame) {
                        const overrides = sampleOverrides(bankData, clip, Math.min(duration, frame / 30));
                        const world = globals(bankData, overrides);
                        for (let j = 0; j < bankSkin.joints.length; ++j) {
                            const m = multiply(c, multiply(world[bankSkin.joints[j]], multiply(bankInvBinds[j], invC)));
                            matrices.push(...m);
                        }
                        muzzles.push(...(bankMuzzleNode < 0 ? [0, 0, 0] : point(c, point(world[bankMuzzleNode], [0, 0, 0]))));
                    }
                    clips.push({ name: clip.name, duration, frames, matrices, muzzles });
                }
            }
            if (!clips.length) {
                // Rig-only bind-pose bank so Mixamo hierarchy, sockets and skinSlot sharing are live before animations land.
                const frames = 2, duration = 1 / 30, matrices = [], muzzles = [];
                const idMat = identity();
                for (let frame = 0; frame < frames; ++frame) {
                    for (let j = 0; j < skin.joints.length; ++j) matrices.push(...idMat);
                    muzzles.push(0, 0, 0);
                }
                clips.push({ name: 'BindPose', duration, frames, matrices, muzzles });
            }
        } else if (skin) {
            const inverseBinds = accessor(template, skin.inverseBindMatrices);
            const sourceClips = template.json.animations ?? [];
            const selected = options.clipNames ? options.clipNames.map(name => {
                const clip = sourceClips.find(clip => clip.name === name);
                if (!clip) throw Error('Missing authored encounter clip: ' + relative + ': ' + name);
                return clip;
            }) : kind === 'human' ? [...sourceClips] : sourceClips.filter(a => ['Reference_A', 'Idle', 'Walk', 'Run', 'Aim_Base', 'Attack_Fire', 'Attack_Melee', 'Jump_Air',
                'Vehicle_Reference', 'Hover_Idle', 'Cruise', 'Boost', 'Steer_Left', 'Steer_Right',
                'Aircraft_Reference', 'Flight_Idle', 'Bank_Left', 'Bank_Right', 'LandingGear_Deploy',
                'LandingGear_Retract', 'Canopy_Open', 'Canopy_Close', 'Cargo_Open', 'Cargo_Close'].includes(a.name));
            if (kind === 'human') selected.push({ name: 'Ride' });
            for (const clip of selected) {
                let duration = Math.max(1 / 30, ...((clip.samplers ?? []).map(s => accessor(template, s.input).at(-1)[0])));
                if (clip.name === 'Ride') duration = 1 / 30;
                const rate = options.animationRate ?? 30;
                const frames = Math.max(2, Math.round(duration * rate) + 1), matrices = [], muzzles = [];
                for (let frame = 0; frame < frames; ++frame) {
                    let overrides = sampleOverrides(template, clip, Math.min(duration, frame / rate));
                    if (kind === 'aircraft' && ['Cruise', 'Boost', 'Flight_Idle'].includes(clip.name)) {
                        const gear = sourceClips.find(a => a.name === 'LandingGear_Retract');
                        for (const [node, transform] of sampleOverrides(template, gear, 1))
                            if (/gear/i.test(template.json.nodes[node].name)) overrides.set(node, transform);
                    }
                    if (clip.name === 'Ride') {
                        overrides = sampleOverrides(template, sourceClips.find(a => a.name === 'Jump_Air'), .22);
                        const aim = sampleOverrides(template, sourceClips.find(a => a.name === 'Aim_Base'), 0);
                        for (const [node, pose] of aim) if (/spine|chest|neck|head|clavicle|arm|hand|weapon|muzzle/.test(template.json.nodes[node].name)) overrides.set(node, pose);
                    }
                    const world = globals(template, overrides);
                    const pelvis = socketNode('pelvis') >= 0 ? socket('pelvis', world)
                        : (socketNode('mixamorig:Hips') >= 0 ? socket('mixamorig:Hips', world) : socket('Hips', world));
                    for (let j = 0; j < skin.joints.length; ++j) {
                        let m = multiply(c, multiply(world[skin.joints[j]], multiply(inverseBinds[j], invC)));
                        if (clip.name === 'Ride') m[14] -= pelvis[2] - .17;
                        matrices.push(...m);
                    }
                    muzzles.push(...socket('muzzle', world));
                }
                clips.push({ name: clip.name, duration, frames, matrices, muzzles });
            }
            if (kind === 'human') {
                // Append shared HUMAN_7H animation banks without duplicating meshes.
                for (const bankRel of ['AnimationBanks/HUMAN_7H_Support', 'AnimationBanks/HUMAN_7H_Transitions',
                    'AnimationBanks/HUMAN_7H_Facility', 'AnimationBanks/HUMAN_7H_Boarding']) {
                    const bankData = load(bankRel);
                    const bankSkin = bankData.json.skins?.[0];
                    if (!bankSkin) throw Error('Shared animation bank missing skin: ' + bankRel);
                    const bankJoints = bankSkin.joints.map(i => bankData.json.nodes[i].name);
                    if (JSON.stringify(bankJoints) !== JSON.stringify(jointNames))
                        throw Error('Shared animation bank skeleton mismatch: ' + bankRel);
                    const bankInvBinds = accessor(bankData, bankSkin.inverseBindMatrices);
                    const bankMuzzleNode = bankData.json.nodes.findIndex(n => n.name === 'muzzle');
                    for (const clip of bankData.json.animations ?? []) {
                        if (clips.some(existing => existing.name === clip.name))
                            throw Error('Duplicate shared animation clip: ' + clip.name);
                        const duration = Math.max(1 / 30, ...((clip.samplers ?? []).map(s => accessor(bankData, s.input).at(-1)[0])));
                        const frames = Math.max(2, Math.round(duration * 30) + 1), matrices = [], muzzles = [];
                        for (let frame = 0; frame < frames; ++frame) {
                            const overrides = sampleOverrides(bankData, clip, Math.min(duration, frame / 30));
                            const world = globals(bankData, overrides);
                            for (let j = 0; j < bankSkin.joints.length; ++j) {
                                const m = multiply(c, multiply(world[bankSkin.joints[j]], multiply(bankInvBinds[j], invC)));
                                matrices.push(...m);
                            }
                            muzzles.push(...(bankMuzzleNode < 0 ? [0, 0, 0] : point(c, point(world[bankMuzzleNode], [0, 0, 0]))));
                        }
                        clips.push({ name: clip.name, duration, frames, matrices, muzzles });
                    }
                }
            }
        }
        animationSamples.set(animationKey, clips);
    }
    if (!vertices.length || vertices.length % 3 || vertices.some(v => v.length !== 25 || v.some(n => !Number.isFinite(n)))) throw Error('Invalid converted mesh: ' + name);
    if (clips.length > maxAnimationClips) throw Error('Animation clip limit exceeded: ' + name);
    for (const lod of authoredLods ?? []) {
        const [lodLo, lodHi] = bounds(lod.vertices);
        lo = lo.map((value, axis) => Math.min(value, lodLo[axis]));
        hi = hi.map((value, axis) => Math.max(value, lodHi[axis]));
    }
    const packed = buildIndexedLodMesh(name, vertices, skin?.joints.length ?? 0, lo, hi,
        authoredLods?.map(lod => lod.vertices));
    assets.push({ name, relative, packed, boneCount: skin?.joints.length ?? 0, clips,
        rig: animationRigs.get(animationKey), lo, hi, physical, sockets });
}

const f32Tmp = new Float32Array(1);
const u32Tmp = new Uint32Array(f32Tmp.buffer);
function floatToHalf(val) {
    if (!Number.isFinite(val)) return 0;
    const clamped = Math.max(-65504, Math.min(65504, val));
    f32Tmp[0] = clamped;
    const x = u32Tmp[0];
    const sign = (x >>> 16) & 0x8000;
    const exp = ((x >>> 23) & 0xff) - 127 + 15;
    let mant = x & 0x007fffff;
    if (exp <= 0) {
        if (exp < -10) return sign;
        mant = (mant | 0x00800000) >>> (1 - exp);
        return sign | ((mant + 0x00001000) >>> 13);
    }
    if (exp >= 31) return sign | 0x7bff;
    return sign | (exp << 10) | ((mant + 0x00001000) >>> 13);
}
function encodeOctNormal(nx, ny, nz) {
    const len = Math.hypot(nx, ny, nz);
    let x = len > 1e-10 ? nx / len : 0;
    let y = len > 1e-10 ? ny / len : 0;
    let z = len > 1e-10 ? nz / len : 1;
    const invL1 = 1 / (Math.abs(x) + Math.abs(y) + Math.abs(z));
    x *= invL1; y *= invL1;
    if (z < 0) {
        const ox = (1 - Math.abs(y)) * (x >= 0 ? 1 : -1);
        const oy = (1 - Math.abs(x)) * (y >= 0 ? 1 : -1);
        x = ox; y = oy;
    }
    return [
        Math.max(-32767, Math.min(32767, Math.round(x * 32767))),
        Math.max(-32767, Math.min(32767, Math.round(y * 32767)))
    ];
}
function quantizeWeights(ws) {
    const raw = ws.map(w => Math.max(0, w) * 255);
    const q = raw.map(v => Math.floor(v));
    let rem = 255 - (q[0] + q[1] + q[2] + q[3]);
    const order = [0, 1, 2, 3].sort((a, b) => (raw[b] - q[b]) - (raw[a] - q[a]));
    for (let i = 0; i < 4 && rem > 0; ++i) {
        if (q[order[i]] < 255) { q[order[i]]++; rem--; }
    }
    for (let i = 3; i >= 0 && rem < 0; --i) {
        if (q[order[i]] > 0) { q[order[i]]--; rem++; }
    }
    return q;
}
function decimateIndices(uniqueMeta, lod0Indices, lo, hi, targetRatio, boneCount, shadowMode) {
    const lod0Tris = lod0Indices.length / 3;
    const targetTris = Math.max(24, Math.round(lod0Tris * targetRatio));
    const spanX = Math.max(1e-4, hi[0] - lo[0]);
    const spanY = Math.max(1e-4, hi[1] - lo[1]);
    const spanZ = Math.max(1e-4, hi[2] - lo[2]);
    const maxSpan = Math.max(spanX, spanY, spanZ);
    const parts = new Map();
    if (!shadowMode && uniqueMeta.some(v => v.part > 0)) {
        for (let i = 0; i < lod0Indices.length; i += 3) {
            const indices = parts.get(uniqueMeta[lod0Indices[i]].part) ?? [];
            indices.push(i);
            parts.set(uniqueMeta[lod0Indices[i]].part, indices);
        }
    }
    const clusterAt = (gridN) => {
        const scale = gridN / maxSpan;
        const clusters = new Map();
        const remap = new Uint32Array(uniqueMeta.length);
        for (let i = 0; i < uniqueMeta.length; ++i) {
            const v = uniqueMeta[i];
            const cx = Math.floor((v.x - lo[0]) * scale);
            const cy = Math.floor((v.y - lo[1]) * scale);
            const cz = Math.floor((v.z - lo[2]) * scale);
            // Shadow proxies and distant LOD2 (<5% screen height) allow seam clustering; LOD1 preserves UV seams.
            if (!shadowMode && targetRatio >= 0.30 && v.uvSeam) {
                remap[i] = i;
                continue;
            }
            const key = shadowMode
                ? `${cx},${cy},${cz},${v.visibility},${boneCount > 0 ? v.domBone : 0}`
                : `${cx},${cy},${cz},${v.part},${v.palette},${v.visibility},${v.surface},${v.textureSlot},${boneCount > 0 ? v.domBone : 0}`;
            let rep = clusters.get(key);
            if (rep === undefined) {
                rep = i;
                clusters.set(key, rep);
            }
            remap[i] = rep;
        }
        const out = [];
        const retained = new Map();
        const seen = new Set();
        for (let i = 0; i < lod0Indices.length; i += 3) {
            const a = remap[lod0Indices[i]], b = remap[lod0Indices[i + 1]], c = remap[lod0Indices[i + 2]];
            if (a === b || b === c || c === a) continue;
            // Preserve winding while deduplicating identical triangles.
            let k0 = a, k1 = b, k2 = c;
            if (k1 < k0 && k1 < k2) { const t = k0; k0 = k1; k1 = k2; k2 = t; }
            else if (k2 < k0 && k2 < k1) { const t = k2; k2 = k1; k1 = k0; k0 = t; }
            const triKey = (BigInt(k0) << 42n) | (BigInt(k1) << 21n) | BigInt(k2);
            if (seen.has(triKey)) continue;
            seen.add(triKey);
            out.push(a, b, c);
            if (parts.size) {
                const part = uniqueMeta[a].part;
                retained.set(part, (retained.get(part) ?? 0) + 1);
            }
        }
        if (parts.size === 0) return out;
        // Thin authored pieces such as cuffs and greaves can vanish on a coarse whole-body grid.
        // Replace the simplified piece with its source triangles if it loses most of its surface.
        const minRetain = targetRatio < 0.30 ? 0.14 : 0.36;
        const minTris = targetRatio < 0.30 ? 4 : 8;
        const restore = new Set();
        for (const [part, triangles] of parts)
            if ((retained.get(part) ?? 0) < Math.min(triangles.length, Math.max(minTris, triangles.length * minRetain)))
                restore.add(part);
        if (!restore.size) return out;
        const repaired = [];
        for (let i = 0; i < out.length; i += 3)
            if (!restore.has(uniqueMeta[out[i]].part)) repaired.push(out[i], out[i + 1], out[i + 2]);
        for (const part of restore)
            for (const i of parts.get(part)) repaired.push(lod0Indices[i], lod0Indices[i + 1], lod0Indices[i + 2]);
        return repaired;
    };
    let low = 3, high = 96;
    let best = null, bestErr = Infinity;
    for (let iter = 0; iter < 8 && low <= high; ++iter) {
        const mid = (low + high) >> 1;
        const cand = clusterAt(mid);
        const tris = cand.length / 3;
        const err = Math.abs(tris - targetTris);
        if (tris >= 16 && tris < lod0Tris && err < bestErr) {
            best = cand;
            bestErr = err;
        }
        if (tris < targetTris) low = mid + 1;
        else high = mid - 1;
    }
    if (!best || best.length < 36 || best.length >= lod0Indices.length * 0.92) return null;
    return best;
}
function buildIndexedLodMesh(name, rawVertices, boneCount, lo, hi, authoredLods) {
    const uniqueBufs = [];
    const uniqueMeta = [];
    const vertMap = new Map();
    const uvByPoint = new Map();
    const streams = [rawVertices, ...(authoredLods ?? [])];
    const sourceIndices = streams.map(vertices => new Array(vertices.length));
    const scratch = Buffer.allocUnsafe(36);
    for (const [lod, vertices] of streams.entries()) for (const [i, v] of vertices.entries()) {
        const [onx, ony] = encodeOctNormal(v[3], v[4], v[5]);
        const hu = floatToHalf(v[21]);
        const hv = floatToHalf(v[22]);
        const r = Math.max(0, Math.min(255, Math.round(v[6] * 255)));
        const g = Math.max(0, Math.min(255, Math.round(v[7] * 255)));
        const b = Math.max(0, Math.min(255, Math.round(v[8] * 255)));
        const a = Math.max(0, Math.min(255, Math.round(v[9] * 255)));
        const palette = v[10] | 0;
        const visibility = v[11] | 0;
        const surface = v[12] | 0;
        const flags = v[23];
        const j0 = v[13] | 0, j1 = v[14] | 0, j2 = v[15] | 0, j3 = v[16] | 0;
        const qw = quantizeWeights([v[17], v[18], v[19], v[20]]);
        scratch.writeFloatLE(v[0], 0);
        scratch.writeFloatLE(v[1], 4);
        scratch.writeFloatLE(v[2], 8);
        scratch.writeInt16LE(onx, 12);
        scratch.writeInt16LE(ony, 14);
        scratch.writeUInt16LE(hu, 16);
        scratch.writeUInt16LE(hv, 18);
        scratch[20] = r; scratch[21] = g; scratch[22] = b; scratch[23] = a;
        scratch[24] = palette; scratch[25] = visibility; scratch[26] = surface; scratch[27] = flags;
        scratch[28] = j0; scratch[29] = j1; scratch[30] = j2; scratch[31] = j3;
        scratch[32] = qw[0]; scratch[33] = qw[1]; scratch[34] = qw[2]; scratch[35] = qw[3];
        const part = v[24] ?? 0;
        const key = scratch.toString('latin1') + part;
        let idx = vertMap.get(key);
        if (idx === undefined) {
            idx = uniqueBufs.length;
            vertMap.set(key, idx);
            uniqueBufs.push(Buffer.from(scratch));
            let domBone = j0, maxW = qw[0];
            if (qw[1] > maxW) { maxW = qw[1]; domBone = j1; }
            if (qw[2] > maxW) { maxW = qw[2]; domBone = j2; }
            if (qw[3] > maxW) { domBone = j3; }
            const textureSlot = flags >> 1;
            const hasUvFlag = (flags & 1) !== 0;
            const meta = { x: v[0], y: v[1], z: v[2], palette, visibility, surface, domBone, textureSlot, part, uvSeam: false };
            if (hasUvFlag || textureSlot) {
                const point = scratch.subarray(0, 12).toString('latin1');
                const uv = `${textureSlot},${hu},${hv}`;
                const first = uvByPoint.get(point);
                if (!first) {
                    uvByPoint.set(point, { uv, vertices: [meta] });
                } else {
                    if (uv !== first.uv && !first.vertices[0].uvSeam)
                        for (const vertex of first.vertices) vertex.uvSeam = true;
                    meta.uvSeam = first.vertices[0].uvSeam;
                    first.vertices.push(meta);
                }
            }
            uniqueMeta.push(meta);
        }
        sourceIndices[lod][i] = idx;
    }
    const lod0Indices = sourceIndices[0];
    const lod0Tris = lod0Indices.length / 3;
    const isGround = name.startsWith('ground/');
    const isSignal = name.startsWith('scenery/City_TrafficSignal');
    const isTransit = name.startsWith('transit/');
    const allIndices = lod0Indices.slice();
    const lodOffsets = [0, 0, 0, 0];
    const lodCounts = [lod0Indices.length, lod0Indices.length, lod0Indices.length, lod0Indices.length];
    if (authoredLods) {
        for (let lod = 1; lod < sourceIndices.length; ++lod) {
            const indices = sourceIndices[lod];
            if (!indices.length || indices.length % 3) throw Error('Invalid authored LOD: ' + name);
            lodOffsets[lod] = allIndices.length;
            lodCounts[lod] = indices.length;
            for (const index of indices) allIndices.push(index);
        }
    } else if (lod0Tris >= 250 && !isGround && !isSignal) {
        if (!isTransit) {
            const lod1 = decimateIndices(uniqueMeta, lod0Indices, lo, hi, 0.48, boneCount, false);
            if (lod1) {
                lodOffsets[1] = allIndices.length;
                lodCounts[1] = lod1.length;
                for (let i = 0; i < lod1.length; ++i) allIndices.push(lod1[i]);
            }
            const lod2 = decimateIndices(uniqueMeta, lod0Indices, lo, hi, 0.22, boneCount, false);
            if (lod2 && lod2.length < lodCounts[1]) {
                lodOffsets[2] = allIndices.length;
                lodCounts[2] = lod2.length;
                for (let i = 0; i < lod2.length; ++i) allIndices.push(lod2[i]);
            } else {
                lodOffsets[2] = lodOffsets[1];
                lodCounts[2] = lodCounts[1];
            }
        }
        const shadow = decimateIndices(uniqueMeta, lod0Indices, lo, hi, 0.24, boneCount, true);
        if (shadow && shadow.length < lodCounts[0] * 0.85) {
            lodOffsets[3] = allIndices.length;
            lodCounts[3] = shadow.length;
            for (let i = 0; i < shadow.length; ++i) allIndices.push(shadow[i]);
        } else {
            lodOffsets[3] = lodOffsets[2];
            lodCounts[3] = lodCounts[2];
        }
    }
    const uniqueVertexCount = uniqueBufs.length;
    const indexBytes = uniqueVertexCount <= 65535 ? 2 : 4;
    const vertexBuffer = Buffer.concat(uniqueBufs);
    const indexBuffer = Buffer.allocUnsafe(allIndices.length * indexBytes);
    if (indexBytes === 2) {
        for (let i = 0; i < allIndices.length; ++i) indexBuffer.writeUInt16LE(allIndices[i], i * 2);
    } else {
        for (let i = 0; i < allIndices.length; ++i) indexBuffer.writeUInt32LE(allIndices[i], i * 4);
    }
    return {
        uniqueVertexCount,
        totalIndexCount: allIndices.length,
        indexBytes,
        lodOffsets,
        lodCounts,
        vertexBuffer,
        indexBuffer
    };
}

const recipes = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/assembly_recipes.json')));
const fitting = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/accessory_fitting_offsets.json')));
const characterDetail = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/character_detail_assemblies.json')));
if (characterDetail.skeleton !== 'HUMAN_7H') throw Error('Character detail skeleton changed');
const roles = ['Explorer', 'Engineer', 'Guard', 'Medic', 'Researcher', 'Miner', 'HeavyCombat', 'Pilot', 'Civilian'];
const examples = ['Player_Explorer', 'Ria_Engineer', 'Kain_Guard', 'Mara_Medic', 'NPC_Researcher', 'NPC_Miner', 'NPC_HeavyCombat', 'NPC_Pilot', 'NPC_Civilian'];
const rosterV4Roles = new Set(['Player_Explorer', 'Kain_Guard', 'Mara_Medic', 'NPC_Researcher', 'NPC_Miner', 'NPC_HeavyCombat', 'NPC_Pilot', 'NPC_Civilian']);
const rosterV4FemaleAuthored = new Set(['Mara_Medic', 'NPC_Researcher', 'NPC_Civilian']);
for (let role = 0; role < roles.length; ++role) for (const gender of ['Male', 'Female']) {
    const ex = examples[role];
    const v4Stem = `CharacterRosterV4/${ex}/${ex}`;
    if (rosterV4Roles.has(ex) && fs.existsSync(path.join(resources, 'Export', v4Stem + '_LOD0.glb'))) {
        // Upgraded CharacterRosterV4 mesh with authored LOD0/1/2/ShadowProxy and 1024px PBR atlases,
        // bound onto the exact 23-bone HUMAN_7H animation rig from Characters/<ex>.glb.
        const authoredFemale = rosterV4FemaleAuthored.has(ex);
        const vertexScale = (gender === 'Female' && !authoredFemale) ? [0.95, 0.95, 0.97]
            : (gender === 'Male' && authoredFemale) ? [1.04, 1.04, 1.02]
            : undefined;
        convert(`character/${gender}/${roles[role]}`, 'Characters/' + ex, 'human', {
            meshSource: v4Stem + '_LOD0',
            lods: [v4Stem + '_LOD1', v4Stem + '_LOD2', v4Stem + '_ShadowProxy'],
            tintable: false,
            vertexScale
        });
        continue;
    }
    const recipe = recipes[ex], body = gender + '_' + recipe.body.split('_')[1];
    if (!characterDetail.body_profiles.includes(body)) throw Error('Character body profile missing: ' + body);
    const originalParts = new Map();
    for (const original of recipe.parts.filter(part => !part.startsWith('Hair'))) {
        const part = original.replace(/(?:Male|Female)_(?:Lean|Normal|Heavy)/g, body);
        if (!originalParts.has(part)) originalParts.set(part, original);
        const outer = characterDetail.outer_assemblies[part];
        if (/_Torso$/.test(part) && !outer) throw Error('Character outer assembly missing: ' + part);
        if (outer && !originalParts.has(outer)) {
            originalParts.set(outer, characterDetail.outer_assemblies[original] ?? outer);
        }
    }
    const template = load('Characters/' + ex);
    const skinColor = recipe.skin ? template.json.materials.find(material => material.name === recipe.skin)
        ?.pbrMetallicRoughness?.baseColorFactor : undefined;
    if (recipe.skin && !skinColor) throw Error('Authored character skin missing: ' + recipe.skin);
    const components = [...originalParts].map(([part, original]) => {
        // An outer harness shares its torso's bind coordinates and fitting offset, exactly once.
        const torso = part.endsWith('_OuterAssembly') ? part.slice(0, -'_OuterAssembly'.length) : part;
        const originalTorso = original.endsWith('_OuterAssembly') ? original.slice(0, -'_OuterAssembly'.length) : original;
        const offset = fitting[body]?.[roles[role]]?.[part] ?? recipe.offsets?.[original]
            ?? fitting[body]?.[roles[role]]?.[torso] ?? recipe.offsets?.[originalTorso] ?? [0, 0, 0];
        // Blender offset (x,y,z) -> GLB (x,z,-y).
        return { data: load('Modules/' + part), offset: [offset[0], offset[2], -offset[1]], skinOverride: skinColor };
    });
    convert(`character/${gender}/${roles[role]}`, 'Characters/' + ex, 'human', { components });
}
for (const hair of ['Buzz', 'SidePart', 'Curls', 'Bob', 'Ponytail', 'Bun']) {
    for (const covered of [false, true]) {
        const part = covered ? ['Ponytail', 'Bun'].includes(hair) ? 'Hair_HatClearance_' + hair : 'Hair_HatClearance_Buzz' : 'Hair_' + hair;
        convert(`hair/${covered ? 'covered/' : ''}${hair}`, 'Characters/Player_Explorer', 'human', { components: [{ data: load('Modules/' + part) }] });
    }
}
const coupeProtoStem = 'Prototypes/LegacyPolish/Coupe_Prototype/Coupe_Prototype';
const hasCoupeProto = fs.existsSync(path.join(resources, 'Export', coupeProtoStem + '_LOD0.glb'));
for (const vehicle of ['Coupe', 'Shuttle', 'Hauler', 'Patrol', 'JetBike']) {
    const fleetStem = `FleetV4/${vehicle}/${vehicle}`;
    if (vehicle === 'Coupe' && hasCoupeProto) {
        convert('vehicle/Coupe', 'Vehicles/Coupe', 'vehicle', {
            meshSource: coupeProtoStem + '_LOD0',
            lods: [coupeProtoStem + '_LOD1', coupeProtoStem + '_LOD2', coupeProtoStem + '_ShadowProxy']
        });
    } else if (fs.existsSync(path.join(resources, 'Export', fleetStem + '_LOD0.glb'))) {
        convert('vehicle/' + vehicle, 'Vehicles/' + vehicle, 'vehicle', {
            meshSource: fleetStem + '_LOD0',
            lods: [fleetStem + '_LOD1', fleetStem + '_LOD2', fleetStem + '_ShadowProxy']
        });
    } else {
        convert('vehicle/' + vehicle, 'Vehicles/' + vehicle, 'vehicle');
    }
}
const colonyV4Path = path.join(resources, 'Documentation/colony_v4_assets.json');
const colonyV4 = JSON.parse(fs.readFileSync(colonyV4Path, 'utf8'));
const colonyV4Source = (entry) => {
    const file = entry?.levels?.LOD0?.file;
    if (!file) return null;
    return file.replace(/^Export[\\/]/i, '').replace(/\.glb$/i, '');
};
const colonyV4ReplacementSource = (legacyFile) => {
    const replId = colonyV4.replacements?.[legacyFile];
    const source = replId ? colonyV4Source(colonyV4.buildings?.[replId]) : null;
    if (!source) throw Error('ColonyV4 replacement missing: ' + legacyFile);
    return source;
};
for (const [name, file, height, footprint] of [
    ['Habitat', 'Habitat_7p2m', 7.2, [3.1725, 2.1613]],
    ['Terraced', 'TerracedPods_10p8m', 10.8, [6.0, 2.1613]],
    ['Workshop', 'Workshop_5p4m', 5.4, [4.1725, 3.1613]],
    ['Dome', 'RibDome_6p5m', 6.5, [4.1131, 4.1131]],
    ['Observatory', 'Observatory_11p5m', 11.5, [4.1131, 4.1131]]]) {
    const src = colonyV4ReplacementSource(file);
    convert('building/' + name, src, 'prop', { normalize: true, height, footprint });
}
const architecture = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/architecture_styles.json')));
for (const [name, file, footprint] of [
    ['SpireHelix', 'Spire_Helix_12F', [8.3838, 8.3838]],
    ['TwinBridge', 'Tower_TwinBridge_16F', [9.75, 5.25]],
    ['ArcologyTerrace', 'Arcology_Terrace_10F', [9.5, 8.75]],
    ['TransitAtrium', 'Civic_TransitAtrium_4F', [11.5, 8.0]],
    ['CourtyardHabitat', 'Habitat_Courtyard_3F', [10.5, 8.5]]]) {
    const style = architecture.styles[file];
    if (!style || !(style.floor_count > 0) || !(style.storey_height_m > 0))
        throw Error('Architecture dimensions missing: ' + file);
    // Match the existing normalized building contract while upgrading to delivered ColonyV4 industrial/concrete prefabs.
    const src = colonyV4ReplacementSource(file);
    const archOpts = { normalize: true, height: style.floor_count * style.storey_height_m, footprint };
    if (name === 'CourtyardHabitat') {
        // Habitat_Courtyard_3F_v4 places upper-floor front Façade/Balconies triangles across the open U-courtyard void (X>5, |Z|<4.25, Y>3.25).
        archOpts.excludeTri = (nName, _mat, pt) =>
            /Fa[cç]ade|Balconies/i.test(nName) && pt[0] > 5.0 && Math.abs(pt[2]) < 4.25 && pt[1] > 3.25;
    }
    convert('building/' + name, src, 'prop', archOpts);
}
const measuredBuildings = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/measured_buildings.json')));
for (const [name, prefab] of Object.entries(measuredBuildings.prefabs)) {
    const dims = prefab.structure_dimensions_m;
    if (!dims || dims.length !== 3 || dims.some(v => !(v > 0)))
        throw Error('Measured building dimensions missing: ' + name);
    const src = colonyV4Source(colonyV4.buildings?.[name]);
    if (!src) throw Error('ColonyV4 measured building missing: ' + name);
    convert('building/' + name, src, 'prop', { normalize: true });
}
for (const name of ['RelaySentinel', 'RiftGrazer', 'VeilWalker']) for (const variant of ['', '_Variant']) convert('creature/' + name + variant, 'Creatures/' + name + variant, 'creature');
for (const [name, file, normalize] of [['box', 'Interior_Crate', true], ['salvage', 'Gear_Engineer_Powerpack', false],
    ['recoveryKit', 'Interior_Med_Kit', false], ['console', 'Interior_Terminal', false], ['telescope', 'Hab_Sensor_Mast', false],
    ['bulkhead', 'Street_Bulkhead_2m', true], ['trafficGate', 'Street_Gate_Frame_4m', true], ['bed', 'Interior_Bed', false],
    ['chair', 'Interior_Chair', false], ['table', 'Interior_Table', false], ['lamp', 'Street_Lamp_3p2m', false],
    ['generator', 'Field_Generator', false], ['breaker', 'Field_Breaker', false], ['beacon', 'Field_Survey_Beacon', false],
    ['relief', 'Ruin_Observer_Relief', false], ['wall', 'Hab_Wall_Solid_2m', true], ['door', 'Hab_Pressure_Door', false],
    ['lantern', 'Mine_Lantern', false], ['support', 'Mine_Support', false], ['ruinPillar', 'Ruin_Pillar', false]])
    convert('prop/' + name, 'Modules/' + file, 'prop', { normalize });
for (const [name, file] of [['concrete', 'Ground_Soil_2m'], ['asphalt', 'Ground_Road_2m'], ['mine', 'Ground_Mine_2m'],
    ['glass', 'Ground_Sand_2m'], ['grass', 'Ground_Grass_2m'], ['sand', 'Ground_Sand_2m']]) convert('ground/' + name, 'Environment/' + file, 'prop', { normalize: true });
convert('ground/metal', 'Modules/Hab_Floor_2m', 'prop', { normalize: true });
for (const [name, file, normalize] of [['rock', 'Nature_Rock_01', true], ['tree', 'Nature_Alien_Tree_01', false],
    ['fungus', 'Nature_Fungal_Cluster', false], ['crystal', 'Nature_Crystal_Cluster', false], ['reeds', 'Nature_Glow_Reeds_01', false]])
    convert('nature/' + name, 'Environment/' + file, 'prop', { normalize });

for (const type of ['Kite_Courier', 'Manta_AirTaxi', 'Mule_Skycrane', 'Warden_Survey'])
    for (const variant of ['', '_Variant']) {
        const fleetStem = `FleetV4/${type}/${type}${variant}`;
        if (fs.existsSync(path.join(resources, 'Export', fleetStem + '_LOD0.glb'))) {
            convert('aircraft/' + type + variant, 'Aircraft/' + type + variant, 'aircraft', {
                meshSource: fleetStem + '_LOD0',
                lods: [fleetStem + '_LOD1', fleetStem + '_LOD2', fleetStem + '_ShadowProxy']
            });
        } else {
            convert('aircraft/' + type + variant, 'Aircraft/' + type + variant, 'aircraft');
        }
    }
if (hasCoupeProto) {
    convert('boarding/Coupe', 'CQ06/Coupe_Boarding', 'vehicle', {
        meshSource: coupeProtoStem + '_LOD0',
        lods: [coupeProtoStem + '_LOD1', coupeProtoStem + '_LOD2', coupeProtoStem + '_ShadowProxy']
    });
} else {
    convert('boarding/Coupe', 'CQ06/Coupe_Boarding', 'vehicle');
}
const courierFleetStem = 'FleetV4/Kite_Courier/Kite_Courier';
if (fs.existsSync(path.join(resources, 'Export', courierFleetStem + '_LOD0.glb'))) {
    convert('boarding/Courier', 'CQ06/Courier_Boarding', 'aircraft', {
        meshSource: courierFleetStem + '_LOD0',
        lods: [courierFleetStem + '_LOD1', courierFleetStem + '_LOD2', courierFleetStem + '_ShadowProxy']
    });
} else {
    convert('boarding/Courier', 'CQ06/Courier_Boarding', 'aircraft');
}
const scenery = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/scenery_assemblies.json')));
for (const name of Object.keys(scenery.assemblies)) {
    convert('scenery/' + name, 'Scenery/' + name, 'prop',
        name === 'City_TrafficSignal' ? { signalState: 0 } : name === 'City_PedestrianHologram_6m' ? { neutralEmission: true } : {});
}
for (const [state, index] of [['Amber', 1], ['Green', 2]])
    convert('scenery/City_TrafficSignal_' + state, 'Scenery/City_TrafficSignal', 'prop', { signalState: index });

// RoadPlan replaced the old road/walk kit. Only its independent aerial guide is still placed.
convert('transit/Transit_AirGuide_Straight_16m', 'Transit/Transit_AirGuide_Straight_16m', 'prop');

const roadPlan = roadPlanCatalog(root, checking);
for (const name of Object.keys(roadPlan.modules)) convert('transit/' + name, 'RoadPlan/' + name, 'prop');

// CQ-11 Mixamo 3-tier modular character catalog (bodies, outfits, skinned/socket attachments).
const mixamoCatalogPath = path.join(resources, 'Documentation/mixamo_characters.json');
if (fs.existsSync(mixamoCatalogPath)) {
    const mixamo = JSON.parse(fs.readFileSync(mixamoCatalogPath, 'utf8'));
    if (mixamo.schema !== 'mixamo_3tier_v1') throw Error('Unsupported mixamo_characters.json schema');
    const sharedBanks = mixamo.animation_banks ?? [];
    for (const body of mixamo.bodies ?? []) {
        convert('modular/body/' + body.id, body.source, 'mixamo_part', {
            animationBanks: sharedBanks,
            defaultSurface: body.surface ?? 'skin',
            tintable: body.tintable ?? false,
            gpuAlbedo: true
        });
    }
    for (const outfit of mixamo.outfits ?? []) {
        convert('modular/outfit/' + outfit.id, outfit.source, 'mixamo_part', {
            animationBanks: sharedBanks,
            defaultSurface: outfit.surface ?? 'fabric',
            tintable: outfit.tintable ?? false,
            gpuAlbedo: true
        });
    }
    for (const att of mixamo.attachments ?? []) {
        const rigid = att.skinned === false || Boolean(att.socket);
        convert('modular/part/' + att.id, att.source, rigid ? 'mixamo_socket' : 'mixamo_part', {
            animationBanks: rigid ? [] : sharedBanks,
            defaultSurface: att.surface ?? (rigid ? 'metal' : 'fabric'),
            tintable: att.tintable ?? false,
            gpuAlbedo: !rigid
        });
    }
}

// CQ-04B v4 procedural city road, junction, grade-separation, signal & streetscape kit (35 modules).
const cq04bCatalogPath = path.join(resources, 'Documentation/cq04b_city_kit_v4.json');
if (fs.existsSync(cq04bCatalogPath)) {
    const cq04b = JSON.parse(fs.readFileSync(cq04bCatalogPath, 'utf8'));
    for (const [id, entry] of Object.entries(cq04b.assets ?? {})) {
        const lod0File = entry?.lods?.LOD0?.file;
        if (!lod0File) continue;
        const stem = lod0File.replace(/\.glb$/i, '');
        convert('cq04b/' + id, 'CQ04B/' + stem, 'prop');
        if (id === 'signal_gantry_4aspect') {
            for (const [state, signalAspects] of Object.entries({
                red: ['red'], amber: ['amber'], green: ['through_green'],
                left: ['red', 'left_arrow'], green_left: ['through_green', 'left_arrow']
            })) convert('cq04b/' + id + '_' + state, 'CQ04B/' + stem, 'prop', {signalAspects, reflectY: true});
        } else if (id === 'signal_pedestrian_pole') {
            for (const [state, signalAspects] of Object.entries({
                stop: ['ped_stop'], walk: ['ped_walk'], flash: ['ped_flash']
            })) convert('cq04b/' + id + '_' + state, 'CQ04B/' + stem, 'prop', {signalAspects});
        }
    }
}

// ColonyV4 newly delivered buildings (14 new archetypes) & props (26 interior/facility/street/nature props).
if (colonyV4) {
    for (const [id, entry] of Object.entries(colonyV4.buildings ?? {})) {
        if (entry?.role !== 'new') continue;
        const src = colonyV4Source(entry);
        if (!src) continue;
        convert('colony_v4/' + id, src, 'prop', { normalize: true });
    }
    for (const [id, entry] of Object.entries(colonyV4.props ?? {})) {
        const src = colonyV4Source(entry);
        if (!src) continue;
        convert('colony_v4/' + id, src, 'prop');
    }
}

// Delivered traversal landmarks retain their authored origin, open passage and metre scale.
const landmarks = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/warp_and_mine_landmarks.json'), 'utf8'));
for (const [id, entry] of Object.entries(landmarks.assets)) {
    convert('colony_v4/' + id, colonyV4Source(entry), 'prop');
}
const encounters = JSON.parse(fs.readFileSync(path.join(resources, 'Documentation/encounter_v4.json'), 'utf8'));
for (const [id, entry] of Object.entries(encounters.assets)) {
    const stems = ['LOD0', 'LOD1', 'LOD2', 'ShadowProxy'].map(lod => {
        const file = entry.lods[lod].file;
        if (!file.startsWith('Export/') || !file.endsWith('.glb')) throw Error('Invalid encounter model path: ' + file);
        return file.slice('Export/'.length, -'.glb'.length);
    });
    convert('colony_v4/' + id, stems[0], 'prop', {
        lods: stems.slice(1), clipNames: Object.keys(entry.clips), animationRate: encounters.baked_rate_hz,
        modelSockets: entry.sockets, tintable: false, neutralEmission: true
    });
}

// OpenWorld Stage 4 delivered v4 assets (Roadworks, Acts 2-4, Epilogue LossZone, Frontier Construction, AircraftPad, Raider Transport).
const openworldV4Path = path.join(resources, 'Documentation/openworld_v4_assets.json');
if (fs.existsSync(openworldV4Path)) {
    const openworldV4 = JSON.parse(fs.readFileSync(openworldV4Path, 'utf8'));
    const underpassCutawayIds = new Set([
        'Underpass_Portal_v4', 'Underpass_Portal_v4_RoadOnly',
        'Underpass_TunnelWall_v4', 'Underpass_TunnelWall_v4_RoadOnly'
    ]);
    for (const [id, entry] of Object.entries(openworldV4.assets ?? {})) {
        const stems = ['LOD0', 'LOD1', 'LOD2', 'ShadowProxy'].map(lod => {
            const file = entry.lods?.[lod]?.file;
            if (!file || !file.startsWith('Export/') || !file.endsWith('.glb')) throw Error('Invalid OpenWorldV4 model path: ' + id + ' ' + lod);
            return file.slice('Export/'.length, -'.glb'.length);
        });
        const openOpts = { lods: stems.slice(1), tintable: false, neutralEmission: true };
        if (id === 'Frontier_RoadEndCap_v4') {
            // Exclude flat ground quads at Y~0 that Z-fight with underlying terrain & road decks; keep 3D temporary_barriers.
            openOpts.excludeNodes = ['transition_surface'];
        }
        convert('colony_v4/' + id, stems[0], 'prop', openOpts);
        if (underpassCutawayIds.has(id)) {
            convert('colony_v4/' + id + '_Cutaway', stems[0], 'prop', {
                lods: stems.slice(1), tintable: false, neutralEmission: true,
                excludeNodes: ['roof_slab', 'roof_guide']
            });
        }
    }
}

// OpenWorld Stage 4 Story Characters (Mixamo 22-bone skinned clothing + Back-socket accessory).
const storyCharsPath = path.join(resources, 'Documentation/openworld_v4_characters.json');
if (fs.existsSync(storyCharsPath)) {
    const storyChars = JSON.parse(fs.readFileSync(storyCharsPath, 'utf8'));
    const mixamoCatalog = fs.existsSync(mixamoCatalogPath) ? JSON.parse(fs.readFileSync(mixamoCatalogPath, 'utf8')) : null;
    const sharedBanks = mixamoCatalog?.animation_banks ?? [];
    for (const [id, part] of Object.entries(storyChars.parts ?? {})) {
        const stems = ['LOD0', 'LOD1', 'LOD2', 'ShadowProxy'].map(lod => {
            const file = part?.[lod]?.file;
            if (!file || !file.startsWith('Export/') || !file.endsWith('.glb')) throw Error('Invalid StoryCharacters_v4 path: ' + id + ' ' + lod);
            return file.slice('Export/'.length, -'.glb'.length);
        });
        if (part.LOD0?.skinned) {
            convert('modular/outfit/' + id, stems[0], 'mixamo_part', {
                lods: stems.slice(1), animationBanks: sharedBanks, defaultSurface: 'fabric',
                tintable: false, gpuAlbedo: true
            });
        } else {
            convert('modular/part/' + id, stems[0], 'mixamo_socket', {
                lods: stems.slice(1), animationBanks: [], defaultSurface: 'metal',
                tintable: false, gpuAlbedo: false
            });
            convert('colony_v4/' + id, stems[0], 'prop', {
                lods: stems.slice(1), tintable: false, neutralEmission: true
            });
        }
    }
    // Upgraded Ria Engineer V4 Prototype (Mixamo 22-bone skinned full character + ribbon hair + equipment atlas).
    const riaV4Stem = 'Prototypes/LegacyPolish/Ria_Engineer_Prototype/Ria_Engineer_Prototype';
    if (fs.existsSync(path.join(resources, 'Export', riaV4Stem + '_LOD0.glb'))) {
        convert('modular/outfit/Ria_Engineer_V4', riaV4Stem + '_LOD0', 'mixamo_part', {
            lods: [riaV4Stem + '_LOD1', riaV4Stem + '_LOD2', riaV4Stem + '_ShadowProxy'],
            animationBanks: sharedBanks, defaultSurface: 'fabric',
            tintable: false, gpuAlbedo: true
        });
    }
}

const chunks = [];
if (auditingMaterials) {
    console.log(JSON.stringify({ models: assets.length, layers: materialLayers.size, primitives: [...auditedMaterials.values()] }));
    process.exit(0);
}
function u32(value) { const b = Buffer.alloc(4); b.writeUInt32LE(value); chunks.push(b); }
function f32(values) { const b = Buffer.alloc(values.length * 4); values.forEach((v, i) => b.writeFloatLE(v, i * 4)); chunks.push(b); }
function text(value) { const b = Buffer.from(value, 'utf8'); u32(b.length); chunks.push(b); }
const banks = [], bankIndices = new Map();
const sampledBankIndices = new Map();
for (const asset of assets) {
    asset.bank = 0;
    if (!asset.clips.length) continue;
    if (sampledBankIndices.has(asset.clips)) { asset.bank = sampledBankIndices.get(asset.clips); continue; }
    const start = chunks.length;
    u32(asset.boneCount); u32(asset.clips.length);
    for (let j = 0; j < asset.boneCount; ++j) {
        text(asset.rig.names[j]); u32(asset.rig.parents[j] + 1); f32(asset.rig.bind[j]);
    }
    u32(asset.rig.samples.length);
    for (const sample of asset.rig.samples) {
        if (!asset.clips.some(c => c.name === sample.clip)) throw Error('Missing blend-space clip: ' + sample.clip);
        text(sample.clip); f32(sample.velocity_mps);
    }
    u32(asset.rig.triangles.length);
    for (const triangle of asset.rig.triangles) for (const index of triangle) u32(index);
    u32(asset.rig.soles.length);
    for (const sole of asset.rig.soles) { u32(sole.bone); f32(sole.point); }
    for (const clip of asset.clips) { text(clip.name); u32(clip.frames); f32([clip.duration]); f32(clip.matrices); f32(clip.muzzles); }
    const bytes = Buffer.concat(chunks.splice(start));
    const hash = crypto.createHash('sha256').update(bytes).digest('hex');
    if (!bankIndices.has(hash)) { banks.push(bytes); bankIndices.set(hash, banks.length); }
    asset.bank = bankIndices.get(hash);
    sampledBankIndices.set(asset.clips, asset.bank);
}
u32(0x41524d45); u32(4); u32(assets.length); u32(banks.length);
chunks.push(...banks);
for (const asset of assets) {
    const p = asset.packed;
    text(asset.name); text(asset.relative);
    u32(p.uniqueVertexCount); u32(p.totalIndexCount); u32(p.indexBytes);
    u32(asset.boneCount); u32(asset.bank);
    for (let k = 0; k < 4; ++k) u32(p.lodOffsets[k]);
    for (let k = 0; k < 4; ++k) u32(p.lodCounts[k]);
    f32([...asset.lo, ...asset.hi, ...asset.physical, ...asset.sockets.flat()]);
    chunks.push(p.vertexBuffer);
    chunks.push(p.indexBuffer);
}
u32(0x32584554); // TEX2, optional texture section after the v4 meshes.
u32(materialTextureSize);
u32(materialLayers.size);
for (const { albedo, normal, orm, occlusion, normalScale, occlusionStrength, detailScale } of materialLayers.values()) {
    const normalPixels = texturePixels(normal, [128, 128, 255, 255]);
    const ormPixels = texturePixels(orm, [255, 255, 0, 0]);
    const occlusionPixels = occlusion === orm ? ormPixels : texturePixels(occlusion, [255, 255, 255, 255]);
    for (let i = 0; i < ormPixels.length; i += 4) {
        ormPixels[i] = Math.round(255 + (occlusionPixels[i] - 255) * occlusionStrength);
        if (normalScale !== 1) {
            for (let axis = 0; axis < 2; ++axis)
                normalPixels[i + axis] = Math.max(0, Math.min(255, Math.round(127.5 + (normalPixels[i + axis] - 127.5) * normalScale)));
        }
    }
    const albedoPixels = texturePixels(albedo, [255, 255, 255, 255]);
    if (detailScale < 1) {
        const average = [0, 0, 0];
        const pixels = albedoPixels.length / 4;
        for (let i = 0; i < albedoPixels.length; i += 4)
            for (let channel = 0; channel < 3; ++channel) average[channel] += albedoPixels[i + channel] / pixels;
        for (let i = 0; i < albedoPixels.length; i += 4)
            for (let channel = 0; channel < 3; ++channel)
                albedoPixels[i + channel] = Math.round(average[channel] + (albedoPixels[i + channel] - average[channel]) * detailScale);
    }
    chunks.push(albedoPixels, normalPixels, ormPixels);
}
const binary = Buffer.concat(chunks), digest = crypto.createHash('sha256').update(binary).digest('hex');
if (binary.length > maxPackBytes) throw Error('Resource pack exceeds the runtime size limit');
const report = { schema: 'game_resource_pack_v4', converter: 'tools/pack-resources.mjs', bytes: binary.length, sha256: digest,
    animationBanks: banks.length,
    buildInputs: buildInputHashes(root),
    textureInputs: Object.fromEntries([...textureInputs].sort()),
    sources: Object.fromEntries([...inputs].sort()), assets: assets.map(a => ({ name: a.name, source: a.relative,
        triangles: a.packed.lodCounts[0] / 3,
        uniqueVertices: a.packed.uniqueVertexCount,
        indexBytes: a.packed.indexBytes,
        lods: { lod0: a.packed.lodCounts[0] / 3, lod1: a.packed.lodCounts[1] / 3,
            lod2: a.packed.lodCounts[2] / 3, shadow: a.packed.lodCounts[3] / 3 },
        bones: a.boneCount, animationBank: a.bank, physical_world_units: a.physical, bounds: [a.lo, a.hi], clips: a.clips.map(c => c.name) })) };
if (checking) {
    if (!fs.existsSync(path.join(output, 'game-assets.bin')) || !fs.readFileSync(path.join(output, 'game-assets.bin')).equals(binary)) throw Error('Resource pack is stale; regenerate it.');
    const previous = JSON.parse(fs.readFileSync(path.join(output, 'manifest.json')));
    if (JSON.stringify(previous.sources) !== JSON.stringify(report.sources)) throw Error('Resource source hashes changed');
    if (JSON.stringify(previous.textureInputs ?? {}) !== JSON.stringify(report.textureInputs)) throw Error('Resource texture inputs changed');
    if (JSON.stringify(previous.buildInputs) !== JSON.stringify(report.buildInputs)) throw Error('Resource build inputs changed');
} else {
    fs.mkdirSync(output, { recursive: true });
    fs.writeFileSync(path.join(output, 'game-assets.bin'), binary);
    fs.writeFileSync(path.join(output, 'manifest.json'), JSON.stringify(report, null, 2) + '\n');
    writeBuildSourceList(root, report);
}
console.log(JSON.stringify({ mode: checking ? 'check' : 'convert', assets: assets.length, bytes: binary.length, sha256: digest }));
