#version 330 core

// MRM instance ABI: one model/albedo record is exactly 16 float32 values
// (64 bytes).  Debug geometry may use the same per-instance stream when a
// native renderer is available; the Noop path validates this contract on CPU.
#define MRM_INSTANCE_STRIDE_BYTES 64

// Debug line/gizmo color contract. The CPU renderer uses the same values.
const vec4 AXIS_X = vec4(239.0, 68.0, 68.0, 1.0) / 255.0;
const vec4 AXIS_Y = vec4(34.0, 197.0, 94.0, 1.0) / 255.0;
const vec4 AXIS_Z = vec4(59.0, 130.0, 246.0, 1.0) / 255.0;
const vec4 SELECTED = vec4(56.0, 189.0, 248.0, 1.0) / 255.0;
const vec4 SNAP_RING = vec4(74.0, 222.0, 128.0, 1.0) / 255.0;
const vec4 TRIGGER = vec4(34.0, 211.0, 238.0, 0.75) / 255.0;
const vec4 KILLER = vec4(239.0, 68.0, 68.0, 0.85) / 255.0;

vec4 mrm_debug_color(const int kind) {
    if (kind == 0) return AXIS_X;
    if (kind == 1) return AXIS_Y;
    if (kind == 2) return AXIS_Z;
    if (kind == 3) return SELECTED;
    if (kind == 4) return SNAP_RING;
    if (kind == 5) return TRIGGER;
    return KILLER;
}

// This file is intentionally a source reference for a line renderer. The
// actual pass can provide a_position, u_viewProjection, and u_color through
// its backend-specific vertex/fragment stages.
