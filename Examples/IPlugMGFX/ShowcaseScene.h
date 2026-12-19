#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <mgfx/mgfx_postprocess.h>

/** Renders a landscape of recent spectra with WebGPU, then composites the widgets over it.
 *  MGFX passes the widgets' layer as the input texture, so panels can refract and blur the scene behind them */
class ShowcaseScene final : public mgfx::PostProcessEffect
{
public:
  static constexpr int kCols = 192; // low to high frequencies
  static constexpr int kRows = 84;
  static constexpr int kMaxPanels = 4;

  /** Matches Uniforms in the shader */
  struct Uniforms
  {
    float width = 1.f, height = 1.f, time = 0.f, level = 0.f;
    float yaw = 0.f, pitch = 0.42f, zoom = 1.f, scroll = 0.f;
    float head = 0.f, heat = 0.f, scale = 1.f, radius = 14.f;
    float panels[kMaxPanels][4] = {}; // x, y, w, h in design units
  };

  Uniforms uniforms;

  ~ShowcaseScene() override { Release(); }

  const char* name() const override { return "showcase"; }

  void PushRow(const std::array<float, kCols>& row)
  {
    mHead = (mHead + 1) % kRows;
    std::copy(row.begin(), row.end(), mHistory.begin() + mHead * kCols);
    mHistoryDirty = true;
  }

  /** Also called when the window is resized */
  bool initialize(const mgfx::PostProcessContext& ctx) override
  {
    if (!mSampler && !CreatePipelines(ctx)) return false;

    ReleaseTexture();
    WGPUTextureDescriptor textureDesc = {};
    textureDesc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    textureDesc.dimension = WGPUTextureDimension_2D;
    textureDesc.size = {static_cast<uint32_t>(ctx.width), static_cast<uint32_t>(ctx.height), 1};
    textureDesc.format = ctx.format;
    textureDesc.mipLevelCount = 1;
    textureDesc.sampleCount = 1;
    mTexture = wgpuDeviceCreateTexture(ctx.device, &textureDesc);
    mTextureView = wgpuTextureCreateView(mTexture, nullptr);
    return mTextureView != nullptr;
  }

  void process(WGPUTextureView input, WGPUTextureView output, WGPUCommandEncoder encoder, const mgfx::PostProcessContext& ctx) override
  {
    uniforms.width = static_cast<float>(ctx.width);
    uniforms.height = static_cast<float>(ctx.height);
    uniforms.head = static_cast<float>(mHead);
    wgpuQueueWriteBuffer(ctx.queue, mUniformBuffer, 0, &uniforms, sizeof(uniforms));

    if (mHistoryDirty)
    {
      wgpuQueueWriteBuffer(ctx.queue, mHistoryBuffer, 0, mHistory.data(), mHistory.size() * sizeof(float));
      mHistoryDirty = false;
    }

    WGPURenderPassEncoder pass = BeginPass(encoder, mTextureView);
    wgpuRenderPassEncoderSetPipeline(pass, mSky);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, mSkyBindings, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderSetPipeline(pass, mRidges);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, mRidgeBindings, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, (kCols - 1) * 12, kRows, 0, 0); // one instance per ridge, far to near
    EndPass(pass);

    // The input can be a different texture each frame
    WGPUBindGroupEntry entries[4] = {};
    entries[0].binding = 0;
    entries[0].buffer = mUniformBuffer;
    entries[0].size = sizeof(Uniforms);
    entries[1].binding = 2;
    entries[1].sampler = mSampler;
    entries[2].binding = 3;
    entries[2].textureView = mTextureView;
    entries[3].binding = 4;
    entries[3].textureView = input;
    WGPUBindGroup bindings = Bind(ctx.device, mComposite, {entries[0], entries[1], entries[2], entries[3]});
    pass = BeginPass(encoder, output);
    wgpuRenderPassEncoderSetPipeline(pass, mComposite);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, bindings, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    EndPass(pass);
    wgpuBindGroupRelease(bindings);
  }

private:
  /** Everything that doesn't depend on the size */
  bool CreatePipelines(const mgfx::PostProcessContext& ctx)
  {
    WGPUShaderSourceWGSL source = {};
    source.chain.sType = WGPUSType_ShaderSourceWGSL;
    source.code = Str(kShader);
    WGPUShaderModuleDescriptor moduleDesc = {};
    moduleDesc.nextInChain = &source.chain;
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(ctx.device, &moduleDesc);
    if (!module) return false;

    mSky = MakePipeline(ctx, module, "fullscreen", "sky");
    mRidges = MakePipeline(ctx, module, "ridge", "ridgeColor");
    mComposite = MakePipeline(ctx, module, "fullscreen", "composite");
    wgpuShaderModuleRelease(module);
    if (!mSky || !mRidges || !mComposite) return false;

    mUniformBuffer = MakeBuffer(ctx.device, sizeof(Uniforms), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    mHistoryBuffer = MakeBuffer(ctx.device, mHistory.size() * sizeof(float), WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
    mHistoryDirty = true;

    mSampler = createLinearSampler(ctx.device);

    WGPUBindGroupEntry uniform = {};
    uniform.binding = 0;
    uniform.buffer = mUniformBuffer;
    uniform.size = sizeof(Uniforms);
    WGPUBindGroupEntry history = {};
    history.binding = 1;
    history.buffer = mHistoryBuffer;
    history.size = mHistory.size() * sizeof(float);
    mSkyBindings = Bind(ctx.device, mSky, {uniform});
    mRidgeBindings = Bind(ctx.device, mRidges, {uniform, history});
    return true;
  }

  static WGPUStringView Str(const char* str) { return {str, WGPU_STRLEN}; }

  static WGPUBuffer MakeBuffer(WGPUDevice device, size_t size, WGPUBufferUsage usage)
  {
    WGPUBufferDescriptor desc = {};
    desc.size = size;
    desc.usage = usage;
    return wgpuDeviceCreateBuffer(device, &desc);
  }

  static WGPURenderPipeline MakePipeline(const mgfx::PostProcessContext& ctx, WGPUShaderModule module, const char* vertex, const char* fragment)
  {
    WGPUBlendState blend = {}; // premultiplied alpha
    blend.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};
    blend.alpha = blend.color;
    WGPUColorTargetState target = {};
    target.format = ctx.format;
    target.blend = &blend;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fragmentState = {};
    fragmentState.module = module;
    fragmentState.entryPoint = Str(fragment);
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;
    WGPURenderPipelineDescriptor desc = {};
    desc.vertex.module = module;
    desc.vertex.entryPoint = Str(vertex);
    desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    desc.multisample.count = 1;
    desc.multisample.mask = 0xFFFFFFFF;
    desc.fragment = &fragmentState;
    return wgpuDeviceCreateRenderPipeline(ctx.device, &desc);
  }

  static WGPUBindGroup Bind(WGPUDevice device, WGPURenderPipeline pipeline, const std::vector<WGPUBindGroupEntry>& entries)
  {
    WGPUBindGroupLayout layout = wgpuRenderPipelineGetBindGroupLayout(pipeline, 0);
    WGPUBindGroupDescriptor desc = {};
    desc.layout = layout;
    desc.entryCount = entries.size();
    desc.entries = entries.data();
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(device, &desc);
    wgpuBindGroupLayoutRelease(layout);
    return group;
  }

  static WGPURenderPassEncoder BeginPass(WGPUCommandEncoder encoder, WGPUTextureView view)
  {
    WGPURenderPassColorAttachment attachment = {};
    attachment.view = view;
    attachment.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    attachment.loadOp = WGPULoadOp_Clear;
    attachment.storeOp = WGPUStoreOp_Store;
    attachment.clearValue = {0., 0., 0., 1.};
    WGPURenderPassDescriptor desc = {};
    desc.colorAttachmentCount = 1;
    desc.colorAttachments = &attachment;
    return wgpuCommandEncoderBeginRenderPass(encoder, &desc);
  }

  static void EndPass(WGPURenderPassEncoder pass)
  {
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
  }

  template <typename T, typename F>
  static void release(T& handle, F func)
  {
    if (handle) func(handle);
    handle = nullptr;
  }

  void ReleaseTexture()
  {
    release(mTextureView, wgpuTextureViewRelease);
    release(mTexture, wgpuTextureRelease);
  }

  void Release()
  {
    ReleaseTexture();
    release(mSkyBindings, wgpuBindGroupRelease);
    release(mRidgeBindings, wgpuBindGroupRelease);
    release(mSky, wgpuRenderPipelineRelease);
    release(mRidges, wgpuRenderPipelineRelease);
    release(mComposite, wgpuRenderPipelineRelease);
    release(mUniformBuffer, wgpuBufferRelease);
    release(mHistoryBuffer, wgpuBufferRelease);
    release(mSampler, wgpuSamplerRelease);
  }

  static constexpr const char* kShader = R"(
const COLS = 192;
const ROWS = 84;

struct Uniforms {
  size: vec2f, time: f32, level: f32,
  yaw: f32, pitch: f32, zoom: f32, scroll: f32,
  head: f32, heat: f32, scale: f32, radius: f32,
  panels: array<vec4f, 4>,
}

@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var<storage, read> history: array<f32>;
@group(0) @binding(2) var samp: sampler;
@group(0) @binding(3) var sceneTex: texture_2d<f32>;
@group(0) @binding(4) var uiTex: texture_2d<f32>;

const ICE = vec3f(0.33, 0.78, 0.86);
const EMBER = vec3f(1.0, 0.40, 0.24);
const PALE = vec3f(1.0, 0.86, 0.70);

@vertex
fn fullscreen(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0.0, 1.0);
}

fn hash(p: vec2f) -> f32 {
  let q = fract(p * vec2f(123.34, 456.21));
  let d = dot(q, q + 45.32);
  return fract((q.x + d) * (q.y + d));
}

fn noise(p: vec2f) -> f32 {
  let i = floor(p);
  let f = fract(p);
  let s = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash(i), hash(i + vec2f(1.0, 0.0)), s.x),
             mix(hash(i + vec2f(0.0, 1.0)), hash(i + vec2f(1.0, 1.0)), s.x), s.y);
}

@fragment
fn sky(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let uv = pos.xy / u.size;
  let p = vec2f((uv.x - 0.5) * u.size.x / u.size.y - u.yaw * 0.6, uv.y);
  var col = mix(vec3f(0.020, 0.024, 0.046), vec3f(0.045, 0.055, 0.095), smoothstep(0.0, 0.5, uv.y));
  // drifting light above the horizon, brighter with the signal
  let n = noise(vec2f(p.x * 2.2 + u.time * 0.05, uv.y * 3.0 - u.time * 0.03))
        * noise(vec2f(p.x * 5.0 - u.time * 0.04, uv.y * 9.0 + u.time * 0.06));
  let band = exp(-pow((uv.y - 0.27) * 6.5, 2.0));
  col += mix(ICE, EMBER, clamp(0.25 + p.x * 0.5 + u.heat * 0.5, 0.0, 1.0)) * n * band * (0.22 + u.level * 0.9);
  // stars
  let cell = floor(pos.xy / (5.0 * u.scale));
  let offset = length(fract(pos.xy / (5.0 * u.scale)) - 0.5) * 5.0;
  let star = step(0.9965, hash(cell)) * smoothstep(1.1, 0.3, offset) * smoothstep(0.30, 0.0, uv.y);
  col += vec3f(0.35) * star * (0.6 + 0.4 * sin(u.time * 1.5 + hash(cell + 7.0) * 40.0));
  return vec4f(col, 1.0);
}

struct Ridge {
  @builtin(position) pos: vec4f,
  @location(0) height: f32,
  @location(1) edge: f32,  // -1 to 1 across the line, or 2 on the fill
  @location(2) fade: f32,
}

fn heightAt(col: u32, row: u32) -> f32 {
  let slot = (u32(u.head) + 1u + row) % u32(ROWS); // row 0 is the oldest
  return history[slot * u32(COLS) + col];
}

fn project(p: vec3f) -> vec4f {
  let cy = cos(u.yaw); let sy = sin(u.yaw);
  let cp = cos(u.pitch); let sp = sin(u.pitch);
  let a = vec3f(cy * p.x + sy * p.z, p.y, cy * p.z - sy * p.x);
  let b = vec3f(a.x, cp * a.y - sp * a.z, cp * a.z + sp * a.y);
  let w = max(4.2 / u.zoom - b.z, 0.05);
  let f = 1.75;
  // raised, because the panels cover the lower half
  return vec4f(b.x * f * u.size.y / u.size.x, b.y * f + 0.24 * w, 0.5 * w, w);
}

fn surface(col: u32, row: u32) -> vec3f {
  let x = f32(col) / f32(COLS - 1) * 2.0 - 1.0;
  let age = f32(ROWS - 1) - f32(row) + u.scroll;
  return vec3f(x * 2.7, heightAt(col, row), 1.7 - age * 0.052);
}

@vertex
fn ridge(@builtin(vertex_index) index: u32, @builtin(instance_index) row: u32) -> Ridge {
  let segments = u32(COLS - 1);
  let corner = index % 6u;
  let right = select(0u, 1u, corner == 1u || corner == 3u || corner == 4u);
  let top = corner == 2u || corner == 4u || corner == 5u;
  let isLine = index >= segments * 6u;
  let col = (index / 6u) % segments;

  let here = surface(col + right, row);
  let age = (f32(ROWS - 1) - f32(row) + u.scroll) / f32(ROWS);
  var out: Ridge;
  out.height = here.y;
  out.fade = smoothstep(1.0, 0.55, age) * smoothstep(0.0, 0.04, age);

  if (isLine) {
    let a = project(surface(col, row));
    let b = project(surface(col + 1u, row));
    let dir = normalize((b.xy / b.w - a.xy / a.w) * u.size + vec2f(1e-5, 0.0));
    let side = select(-1.0, 1.0, top);
    let halfWidth = (0.9 + 0.9 * (1.0 - age)) * u.scale;
    var p = select(a, b, right == 1u);
    p = vec4f(p.xy + vec2f(-dir.y, dir.x) * side * halfWidth * 2.0 / u.size * p.w, p.zw);
    out.pos = p;
    out.edge = side;
  } else {
    out.pos = project(vec3f(here.x, select(-0.35, here.y, top), here.z));
    out.edge = 2.0;
  }
  return out;
}

@fragment
fn ridgeColor(in: Ridge) -> @location(0) vec4f {
  let h = clamp(in.height * 1.25, 0.0, 1.0);
  var tint = mix(ICE * 0.55, ICE, smoothstep(0.02, 0.25, h));
  tint = mix(tint, EMBER, smoothstep(0.22 - u.heat * 0.15, 0.62 - u.heat * 0.2, h));
  tint = mix(tint, PALE, smoothstep(0.65, 1.0, h));
  if (in.edge > 1.5) {
    return vec4f((vec3f(0.022, 0.027, 0.050) + tint * h * 0.10) * in.fade, 1.0) * vec4f(1.0, 1.0, 1.0, in.fade);
  }
  let alpha = smoothstep(1.0, 0.35, abs(in.edge)) * in.fade * (0.35 + 0.65 * smoothstep(0.0, 0.3, h));
  return vec4f(tint * alpha, alpha);
}

fn boxDistance(p: vec2f, box: vec4f, r: f32) -> f32 {
  let q = abs(p - box.xy - box.zw * 0.5) - box.zw * 0.5 + r;
  return length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

@fragment
fn composite(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let uv = pos.xy / u.size;
  var col = textureSampleLevel(sceneTex, samp, uv, 0.0).rgb;

  let p = pos.xy / u.scale;
  for (var i = 0; i < 4; i++) {
    let box = u.panels[i];
    if (box.z <= 0.0) { continue; }
    let d = boxDistance(p, box, u.radius);
    col *= 1.0 - 0.45 * exp(-max(d, 0.0) * 0.09) * step(0.0, d); // shadow
    if (d > 0.5) { continue; }

    // bend the scene near the rim, then blur it with a golden-angle spiral
    let rim = exp(d * 0.16);
    let toCentre = normalize(box.xy + box.zw * 0.5 - p);
    let start = (p + toCentre * rim * 22.0) * u.scale;
    let spin = hash(pos.xy) * 6.283;
    var blurred = vec3f(0.0);
    for (var s = 0; s < 28; s++) {
      let angle = f32(s) * 2.39996 + spin;
      let radius = sqrt((f32(s) + 0.5) / 28.0) * 20.0 * u.scale;
      blurred += textureSampleLevel(sceneTex, samp, (start + vec2f(cos(angle), sin(angle)) * radius) / u.size, 0.0).rgb;
    }
    var glass = blurred / 28.0 * 0.62 + vec3f(0.030, 0.034, 0.052);
    let light = clamp(1.0 - (p.y - box.y) / box.w, 0.0, 1.0);
    glass += vec3f(0.75, 0.85, 1.0) * exp(-pow((d + 0.8) * 1.1, 2.0)) * (0.08 + 0.22 * light);
    col = mix(col, glass, clamp(0.5 - d, 0.0, 1.0));
  }

  let ui = textureSampleLevel(uiTex, samp, uv, 0.0); // premultiplied
  col = col * (1.0 - ui.a) + ui.rgb;
  col += (hash(pos.xy + fract(u.time)) - 0.5) / 255.0; // dither the gradients
  return vec4f(col, 1.0);
}
)";

  std::vector<float> mHistory = std::vector<float>(kRows * kCols, 0.f);
  int mHead = 0;
  bool mHistoryDirty = true;

  WGPURenderPipeline mSky = nullptr;
  WGPURenderPipeline mRidges = nullptr;
  WGPURenderPipeline mComposite = nullptr;
  WGPUBindGroup mSkyBindings = nullptr;
  WGPUBindGroup mRidgeBindings = nullptr;
  WGPUBuffer mUniformBuffer = nullptr;
  WGPUBuffer mHistoryBuffer = nullptr;
  WGPUTexture mTexture = nullptr;
  WGPUTextureView mTextureView = nullptr;
  WGPUSampler mSampler = nullptr;
};
