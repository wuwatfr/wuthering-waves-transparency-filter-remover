// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 WuwaTFR contributors

// Compile with the pinned DXC from this directory. -Od keeps the two
// Mask calls separate so the detector must pair distinct fade instances.
// dxc -T ps_6_0 -E main -Od -Fc paired_rgb_discard.ll paired_rgb_discard.hlsl
// Drop the listing before target datalayout and strip trailing whitespace.
cbuffer TestControls : register(b0) {
  // The two coverage inputs precede the gate by 20 and 16 bytes.
  float nearFade : packoffset(c0.x);
  float opacity : packoffset(c0.y);
  float exponent : packoffset(c0.z);
  float enabled : packoffset(c1.y);
};

static const float levels[9] = {
  0.05, 0.45, 0.85, 0.65, 0.15, 0.35, 0.25, 0.75, 0.55
};

float Mask(float2 pixel) {
  float value = 1.0;
  [branch]
  if (enabled > 0.0) {
    int2 cell = int2(pixel) % 3;
    float level = levels[3 * cell.x + cell.y];
    float coverage = min(nearFade, opacity);
    value = min(max(coverage * 2.0 - level, 0.0), 1.0) + 0.25;
  }
  return min(saturate(value), 1.0);
}

float4 main(float4 position : SV_Position, float3 tint : COLOR) : SV_Target {
  clip(Mask(position.xy) - 0.5);
  float3 color = tint * Mask(position.xy);
  return float4(exp2(log2(color) * exponent), 1.0);
}
