#include "lucide_icons.h"

#include <algorithm>

namespace {

enum class PathOpKind : uint8_t { Move, Line, Bezier, Arc, Close };

struct PathOp {
    PathOpKind kind;
    float a, b, c, d, e, f;
    bool flag1, flag2;
};

struct RectDef { float x, y, w, h, rx, ry; };
struct CircleDef { float cx, cy, r; };

struct IconDef {
    const PathOp* ops;
    uint16_t opCount;
    const RectDef* rects;
    uint16_t rectCount;
    const CircleDef* circles;
    uint16_t circleCount;
};

constexpr PathOp kOps_Mic[] = {
    { PathOpKind::Move, 12.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 19.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 5.0f, 12.0f, 7.0f, 7.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 5.0f, 10.0f, 0, 0, 0, 0, false, false },
};
constexpr RectDef kRects_Mic[] = {
    { 9.0f, 2.0f, 6.0f, 13.0f, 3.0f, 3.0f },
};
constexpr PathOp kOps_MicOff[] = {
    { PathOpKind::Move, 12.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 15.0f, 9.34f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 15.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 9.32f, 3.67f, 3.0f, 3.0f, 0.0f, 0, false, false },
    { PathOpKind::Move, 16.95f, 16.95f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 5.0f, 12.0f, 7.0f, 7.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 5.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.89f, 13.23f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 19.0f, 12.0f, 7.0f, 7.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 19.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 9.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 9.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 14.12f, 14.12f, 3.0f, 3.0f, 0.0f, 0, false, false },
};
constexpr PathOp kOps_Touchpad[] = {
    { PathOpKind::Move, 2.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 14.0f, 0, 0, 0, 0, false, false },
};
constexpr RectDef kRects_Touchpad[] = {
    { 2.0f, 4.0f, 20.0f, 16.0f, 2.0f, 2.0f },
};
constexpr PathOp kOps_TouchpadOff[] = {
    { PathOpKind::Move, 12.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 19.656f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.0f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 2.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 4.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Move, 9.656f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 22.0f, 6.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 22.0f, 16.344f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Keyboard[] = {
    { PathOpKind::Move, 10.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 10.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.01f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 14.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 16.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.01f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 6.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 6.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 7.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 17.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.01f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr RectDef kRects_Keyboard[] = {
    { 2.0f, 4.0f, 20.0f, 16.0f, 2.0f, 2.0f },
};
constexpr PathOp kOps_KeyboardOff[] = {
    { PathOpKind::Move, 20.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 22.0f, 6.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Move, 22.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 16.41f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 7.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 9.69f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 14.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.0f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 2.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 4.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Move, 6.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 6.01f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.01f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Lock[] = {
    { PathOpKind::Move, 7.0f, 11.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 7.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 17.0f, 7.0f, 5.0f, 5.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 17.0f, 11.0f, 0, 0, 0, 0, false, false },
};
constexpr RectDef kRects_Lock[] = {
    { 3.0f, 11.0f, 18.0f, 11.0f, 2.0f, 2.0f },
};
constexpr PathOp kOps_LockOpen[] = {
    { PathOpKind::Move, 7.0f, 11.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 7.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 16.9f, 6.0f, 5.0f, 5.0f, 0.0f, 0, false, true },
};
constexpr RectDef kRects_LockOpen[] = {
    { 3.0f, 11.0f, 18.0f, 11.0f, 2.0f, 2.0f },
};
constexpr PathOp kOps_Gauge[] = {
    { PathOpKind::Move, 12.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 3.34f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.66f, 19.0f, 10.0f, 10.0f, 0.0f, 0, true, true },
};
constexpr PathOp kOps_BatteryCharging[] = {
    { PathOpKind::Move, 11.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 9.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 14.856f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 18.0f, 8.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 18.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 16.0f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 13.065f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 22.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 5.14f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.0f, 16.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 2.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 6.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 6.936f, 6.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Moon[] = {
    { PathOpKind::Move, 20.985f, 12.486f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 11.512f, 3.014f, 9.0f, 9.0f, 0.0f, 0, true, true },
    { PathOpKind::Bezier, 11.917f, 2.992f, 12.129f, 3.474f, 11.914f, 3.817f, false, false },
    { PathOpKind::Arc, 20.182f, 12.085f, 6.0f, 6.0f, 0.0f, 0, false, false },
    { PathOpKind::Bezier, 20.526f, 11.87f, 21.007f, 12.081f, 20.985f, 12.486f, false, false },
};
constexpr PathOp kOps_Usb[] = {
    { PathOpKind::Move, 4.7f, 19.3f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 9.26f, 7.68f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 5.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 7.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 10.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 15.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.5f, 12.5f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 11.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 13.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_Usb[] = {
    { 10.0f, 7.0f, 1.0f },
    { 4.0f, 20.0f, 1.0f },
};
constexpr PathOp kOps_Zap[] = {
    { PathOpKind::Move, 15.914f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 13.44f, 2.439f, 1.5f, 1.5f, 0.0f, 0, false, false },
    { PathOpKind::Line, 4.44f, 11.439f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 5.5f, 14.0f, 1.5f, 1.5f, 0.0f, 0, false, false },
    { PathOpKind::Line, 9.502f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 9.973f, 14.666f, 0.5f, 0.5f, 0.0f, 0, false, true },
    { PathOpKind::Line, 8.086f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.561f, 21.56f, 1.5f, 1.5f, 0.0f, 0, false, false },
    { PathOpKind::Line, 19.561f, 12.56f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 18.5f, 10.0f, 1.5f, 1.5f, 0.0f, 0, false, false },
    { PathOpKind::Line, 14.503f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 14.031f, 9.333f, 0.5f, 0.5f, 0.0f, 0, false, true },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Laptop[] = {
    { PathOpKind::Move, 18.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.0f, 7.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 20.0f, 15.526f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.212f, 16.423f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 21.28f, 18.55f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.38f, 20.0f, 1.0f, 1.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 3.62f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.72f, 18.55f, 1.0f, 1.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 3.788f, 16.423f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 15.526f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 4.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 6.0f, 5.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.054f, 15.987f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.946f, 15.987f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Power[] = {
    { PathOpKind::Move, 12.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.4f, 6.6f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 5.63f, 6.64f, 9.0f, 9.0f, 0.0f, 0, true, true },
};
constexpr PathOp kOps_Cpu[] = {
    { PathOpKind::Move, 12.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 17.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 17.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 17.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 17.0f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 2.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 7.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 7.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 7.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 7.0f, 4.0f, 0, 0, 0, 0, false, false },
};
constexpr RectDef kRects_Cpu[] = {
    { 4.0f, 4.0f, 16.0f, 16.0f, 2.0f, 2.0f },
    { 8.0f, 8.0f, 8.0f, 8.0f, 1.0f, 1.0f },
};
constexpr PathOp kOps_SlidersHorizontal[] = {
    { PathOpKind::Move, 10.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 14.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 16.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 21.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 8.0f, 10.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.0f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_Ellipsis[] = {
    { 12.0f, 12.0f, 1.0f },
    { 19.0f, 12.0f, 1.0f },
    { 5.0f, 12.0f, 1.0f },
};
constexpr PathOp kOps_Info[] = {
    { PathOpKind::Move, 12.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.01f, 8.0f, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_Info[] = {
    { 12.0f, 12.0f, 10.0f },
};
constexpr PathOp kOps_Camera[] = {
    { PathOpKind::Move, 13.997f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 15.757f, 5.05f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 16.243f, 5.95f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 18.003f, 7.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 20.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 22.0f, 9.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 22.0f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.0f, 20.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 4.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.0f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 2.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 7.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 5.997f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 7.756f, 5.952f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 8.245f, 5.048f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.004f, 4.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_Camera[] = {
    { 12.0f, 13.0f, 3.0f },
};
constexpr PathOp kOps_CameraOff[] = {
    { PathOpKind::Move, 14.564f, 14.558f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.442f, 10.437f, 3.0f, 3.0f, 0.0f, 0, true, true },
    { PathOpKind::Move, 2.0f, 2.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 22.0f, 22.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 20.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 2.0f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 2.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 7.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 5.997f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 6.816f, 6.825f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Move, 9.695f, 4.024f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.004f, 4.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 13.997f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 15.757f, 5.05f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 16.243f, 5.95f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 18.003f, 7.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 20.0f, 7.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 22.0f, 9.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 22.0f, 16.344f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Command[] = {
    { PathOpKind::Move, 15.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 15.0f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 18.0f, 15.0f, 3.0f, 3.0f, 0.0f, 0, true, false },
    { PathOpKind::Line, 6.0f, 15.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 9.0f, 18.0f, 3.0f, 3.0f, 0.0f, 0, true, false },
    { PathOpKind::Line, 9.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 6.0f, 9.0f, 3.0f, 3.0f, 0.0f, 0, true, false },
    { PathOpKind::Line, 18.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 15.0f, 6.0f, 3.0f, 3.0f, 0.0f, 0, true, false },
};
constexpr PathOp kOps_ChevronDown[] = {
    { PathOpKind::Move, 6.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 15.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.0f, 9.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_TriangleAlert[] = {
    { PathOpKind::Move, 21.73f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 13.73f, 4.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.25f, 4.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 2.25f, 18.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 21.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 20.0f, 21.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 21.73f, 18.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Move, 12.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 13.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.01f, 17.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_ArrowBigUpDash[] = {
    { PathOpKind::Move, 14.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 15.0f, 15.0f, 1.0f, 1.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 15.0f, 13.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 16.0f, 12.0f, 1.0f, 1.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 19.293f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 19.793f, 10.793f, 0.707f, 0.707f, 0.0f, 0, false, false },
    { PathOpKind::Line, 12.854f, 3.854f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 11.146f, 3.854f, 1.207f, 1.207f, 0.0f, 0, false, false },
    { PathOpKind::Line, 4.206f, 10.794f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.706f, 12.0f, 0.707f, 0.707f, 0.0f, 0, false, false },
    { PathOpKind::Line, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 9.0f, 13.0f, 1.0f, 1.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 9.0f, 15.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 10.0f, 16.0f, 1.0f, 1.0f, 0.0f, 0, false, false },
    { PathOpKind::Close, 0, 0, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 9.0f, 20.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 15.0f, 20.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Hash[] = {
    { PathOpKind::Move, 4.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 4.0f, 15.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 20.0f, 15.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 10.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.0f, 21.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 16.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 14.0f, 21.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Check[] = {
    { PathOpKind::Move, 20.0f, 6.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 9.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 4.0f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_Circle[] = {
    { 12.0f, 12.0f, 10.0f },
};
constexpr PathOp kOps_CircleCheck[] = {
    { PathOpKind::Move, 16.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 10.5f, 14.5f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 8.0f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr CircleDef kCircles_CircleCheck[] = {
    { 12.0f, 12.0f, 10.0f },
};
constexpr PathOp kOps_RefreshCw[] = {
    { PathOpKind::Move, 3.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 12.0f, 3.0f, 9.0f, 9.0f, 0.0f, 0, false, true },
    { PathOpKind::Arc, 18.74f, 5.74f, 9.75f, 9.75f, 0.0f, 0, false, true },
    { PathOpKind::Line, 21.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 21.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 16.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 21.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 12.0f, 21.0f, 9.0f, 9.0f, 0.0f, 0, false, true },
    { PathOpKind::Arc, 5.26f, 18.26f, 9.75f, 9.75f, 0.0f, 0, false, true },
    { PathOpKind::Line, 3.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 8.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.0f, 16.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 3.0f, 21.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_ExternalLink[] = {
    { PathOpKind::Move, 15.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 21.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 21.0f, 9.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 10.0f, 14.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 21.0f, 3.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 18.0f, 13.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 18.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 16.0f, 21.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 5.0f, 21.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 3.0f, 19.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 3.0f, 8.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 5.0f, 6.0f, 2.0f, 2.0f, 0.0f, 0, false, true },
    { PathOpKind::Line, 11.0f, 6.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_ArrowLeft[] = {
    { PathOpKind::Move, 12.0f, 19.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 5.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 19.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 5.0f, 12.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_ArrowRight[] = {
    { PathOpKind::Move, 5.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Move, 12.0f, 5.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 19.0f, 12.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Line, 12.0f, 19.0f, 0, 0, 0, 0, false, false },
};
constexpr PathOp kOps_Bell[] = {
    { PathOpKind::Move, 10.268f, 21.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 13.732f, 21.0f, 2.0f, 2.0f, 0.0f, 0, false, false },
    { PathOpKind::Move, 3.262f, 15.326f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 4.0f, 17.0f, 1.0f, 1.0f, 0.0f, 0, false, false },
    { PathOpKind::Line, 20.0f, 17.0f, 0, 0, 0, 0, false, false },
    { PathOpKind::Arc, 20.74f, 15.327f, 1.0f, 1.0f, 0.0f, 0, false, false },
    { PathOpKind::Bezier, 19.41f, 13.956f, 18.0f, 12.499f, 18.0f, 8.0f, false, false },
    { PathOpKind::Arc, 6.0f, 8.0f, 6.0f, 6.0f, 0.0f, 0, false, false },
    { PathOpKind::Bezier, 6.0f, 12.499f, 4.589f, 13.956f, 3.262f, 15.326f, false, false },
};
constexpr PathOp kOps_Minus[] = {
    { PathOpKind::Move, 5.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 19.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr RectDef kRects_Square[] = {
    { 3.000f, 3.000f, 18.000f, 18.000f, 2.000f, 2.000f },
};
constexpr PathOp kOps_Copy[] = {
    { PathOpKind::Move, 4.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Bezier, 2.900f, 16.000f, 2.000f, 15.100f, 2.000f, 14.000f, false, false },
    { PathOpKind::Line, 2.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Bezier, 2.000f, 2.900f, 2.900f, 2.000f, 4.000f, 2.000f, false, false },
    { PathOpKind::Line, 14.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Bezier, 15.100f, 2.000f, 16.000f, 2.900f, 16.000f, 4.000f, false, false },
};
constexpr RectDef kRects_Copy[] = {
    { 8.000f, 8.000f, 14.000f, 14.000f, 2.000f, 2.000f },
};
constexpr PathOp kOps_X[] = {
    { PathOpKind::Move, 18.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 6.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 18.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_ChevronUp[] = {
    { PathOpKind::Move, 18.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 9.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_ChevronLeft[] = {
    { PathOpKind::Move, 15.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 9.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 15.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_ChevronRight[] = {
    { PathOpKind::Move, 9.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 15.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 9.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Plus[] = {
    { PathOpKind::Move, 5.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 19.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 5.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 19.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Trash2[] = {
    { PathOpKind::Move, 10.000f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 10.000f, 17.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 14.000f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 14.000f, 17.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 19.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 19.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 17.000f, 22.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 7.000f, 22.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 5.000f, 20.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 5.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 3.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 21.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 8.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 10.000f, 2.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 14.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 16.000f, 4.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 16.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Play[] = {
    { PathOpKind::Move, 5.000f, 5.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 8.008f, 3.272f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 20.005f, 10.270f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 20.008f, 13.728f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 8.008f, 20.728f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 5.000f, 19.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Monitor[] = {
    { PathOpKind::Move, 8.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 16.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 17.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr RectDef kRects_Monitor[] = {
    { 2.000f, 3.000f, 20.000f, 14.000f, 2.000f, 2.000f },
};
constexpr PathOp kOps_Settings[] = {
    { PathOpKind::Move, 9.671f, 4.136f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 14.330f, 4.136f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 17.649f, 6.051f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 19.979f, 10.084f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 19.979f, 13.915f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 17.649f, 17.948f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 14.330f, 19.863f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 9.671f, 19.863f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 6.351f, 17.948f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 4.021f, 13.915f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 4.021f, 10.084f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 6.350f, 6.051f, 2.340f, 2.340f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 9.669f, 4.136f, 2.340f, 2.340f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_Settings[] = {
    { 12.000f, 12.000f, 3.000f },
};
constexpr PathOp kOps_Sun[] = {
    { PathOpKind::Move, 12.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 22.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 4.930f, 4.930f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.340f, 6.340f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.660f, 17.660f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 19.070f, 19.070f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 2.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 20.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 22.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 6.340f, 17.660f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.930f, 19.070f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 19.070f, 4.930f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.660f, 6.340f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_Sun[] = {
    { 12.000f, 12.000f, 4.000f },
};
constexpr PathOp kOps_Fan[] = {
    { PathOpKind::Move, 10.827f, 16.379f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 2.209f, 9.377f, 6.082f, 6.082f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 7.621f, 10.827f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 14.623f, 2.209f, 6.082f, 6.082f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 13.173f, 7.621f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 21.791f, 14.623f, 6.082f, 6.082f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 16.379f, 13.173f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 9.377f, 21.791f, 6.082f, 6.082f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 12.010f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Thermometer[] = {
    { PathOpKind::Move, 14.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 14.000f, 14.540f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 10.000f, 14.540f, 4.000f, 4.000f, 0.000f, 0.000f, true, true },
    { PathOpKind::Line, 10.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 14.000f, 4.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
};
constexpr PathOp kOps_Save[] = {
    { PathOpKind::Move, 15.200f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 16.600f, 3.600f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 20.400f, 7.400f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 21.000f, 8.800f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 21.000f, 19.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 19.000f, 21.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 5.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 3.000f, 19.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 3.000f, 5.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 5.000f, 3.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.000f, 14.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 16.000f, 13.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 13.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 7.000f, 14.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 7.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 7.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 7.000f, 7.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 8.000f, 8.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 15.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Folder[] = {
    { PathOpKind::Move, 20.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 22.000f, 18.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 22.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 20.000f, 6.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.100f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 10.410f, 5.100f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 9.600f, 3.900f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 7.930f, 3.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 2.000f, 5.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 2.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 4.000f, 20.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_FileText[] = {
    { PathOpKind::Move, 6.000f, 22.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 4.000f, 20.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 4.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 6.000f, 2.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 14.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 15.704f, 2.706f, 2.400f, 2.400f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 19.292f, 6.294f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 20.000f, 8.000f, 2.400f, 2.400f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 20.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 18.000f, 22.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 14.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 14.000f, 7.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 15.000f, 8.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 20.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 10.000f, 9.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 9.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 16.000f, 13.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 13.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 16.000f, 17.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 17.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Download[] = {
    { PathOpKind::Move, 12.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 21.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 21.000f, 19.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 19.000f, 21.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 5.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 3.000f, 19.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 3.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 7.000f, 10.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.000f, 10.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Upload[] = {
    { PathOpKind::Move, 12.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 7.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 21.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 21.000f, 19.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 19.000f, 21.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 5.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 3.000f, 19.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 3.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_RotateCcw[] = {
    { PathOpKind::Move, 3.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 12.000f, 3.000f, 9.000f, 9.000f, 0.000f, 0.000f, true, false },
    { PathOpKind::Arc, 5.260f, 5.740f, 9.750f, 9.750f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 3.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 3.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 3.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Eye[] = {
    { PathOpKind::Move, 2.062f, 12.348f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 2.062f, 11.652f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 21.938f, 11.652f, 10.750f, 10.750f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 21.938f, 12.348f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 2.062f, 12.348f, 10.750f, 10.750f, 0.000f, 0.000f, false, true },
};
constexpr CircleDef kCircles_Eye[] = {
    { 12.000f, 12.000f, 3.000f },
};
constexpr PathOp kOps_Image[] = {
    { PathOpKind::Move, 21.000f, 15.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.914f, 11.914f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 15.086f, 11.914f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr RectDef kRects_Image[] = {
    { 3.000f, 3.000f, 18.000f, 18.000f, 2.000f, 2.000f },
};
constexpr CircleDef kCircles_Image[] = {
    { 9.000f, 9.000f, 2.000f },
};
constexpr PathOp kOps_Palette[] = {
    { PathOpKind::Move, 12.000f, 22.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 12.000f, 2.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 22.000f, 11.000f, 10.000f, 9.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Arc, 17.000f, 16.000f, 5.000f, 5.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 14.750f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 13.350f, 18.800f, 1.750f, 1.750f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 13.650f, 19.200f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 12.250f, 22.000f, 1.750f, 1.750f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_Palette[] = {
    { 13.500f, 6.500f, 0.500f },
    { 17.500f, 10.500f, 0.500f },
    { 6.500f, 12.500f, 0.500f },
    { 8.500f, 7.500f, 0.500f },
};
constexpr PathOp kOps_MemoryStick[] = {
    { PathOpKind::Move, 12.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 10.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 16.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 16.000f, 10.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 16.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 16.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 2.000f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 3.500f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 20.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 20.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 20.500f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 22.000f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 4.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 8.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 10.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 8.000f, 18.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 8.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr RectDef kRects_MemoryStick[] = {
    { 2.000f, 6.000f, 20.000f, 10.000f, 2.000f, 2.000f },
};
constexpr PathOp kOps_Activity[] = {
    { PathOpKind::Move, 22.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 19.520f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 17.590f, 13.460f, 2.000f, 2.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 15.240f, 21.820f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 14.760f, 21.820f, 0.250f, 0.250f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 9.240f, 2.180f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 8.760f, 2.180f, 0.250f, 0.250f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.410f, 10.540f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 4.490f, 12.000f, 2.000f, 2.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Line, 2.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_Timer[] = {
    { PathOpKind::Move, 10.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 14.000f, 2.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 14.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 15.000f, 11.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_Timer[] = {
    { 12.000f, 14.000f, 8.000f },
};
constexpr PathOp kOps_Clock[] = {
    { PathOpKind::Move, 12.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 16.000f, 14.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_Clock[] = {
    { 12.000f, 12.000f, 10.000f },
};
constexpr PathOp kOps_Wifi[] = {
    { PathOpKind::Move, 12.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.010f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 2.000f, 8.820f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 22.000f, 8.820f, 15.000f, 15.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Move, 5.000f, 12.859f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 19.000f, 12.859f, 10.000f, 10.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Move, 8.500f, 16.429f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 15.500f, 16.429f, 5.000f, 5.000f, 0.000f, 0.000f, false, true },
};
constexpr PathOp kOps_ShieldAlert[] = {
    { PathOpKind::Move, 20.000f, 13.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Bezier, 20.000f, 18.000f, 16.500f, 20.500f, 12.340f, 21.950f, false, false },
    { PathOpKind::Arc, 11.670f, 21.940f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Bezier, 7.500f, 20.500f, 4.000f, 18.000f, 4.000f, 13.000f, false, false },
    { PathOpKind::Line, 4.000f, 6.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Arc, 5.000f, 5.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Bezier, 7.000f, 5.000f, 9.500f, 3.800f, 11.240f, 2.280f, false, false },
    { PathOpKind::Arc, 12.760f, 2.280f, 1.170f, 1.170f, 0.000f, 0.000f, false, true },
    { PathOpKind::Bezier, 14.510f, 3.810f, 17.000f, 5.000f, 19.000f, 5.000f, false, false },
    { PathOpKind::Arc, 20.000f, 6.000f, 1.000f, 1.000f, 0.000f, 0.000f, false, true },
    { PathOpKind::Close, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 8.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.010f, 16.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr PathOp kOps_SunDim[] = {
    { PathOpKind::Move, 12.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.010f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 20.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 20.010f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.010f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 4.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.010f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.657f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.667f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.657f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.667f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 6.343f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.353f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 6.343f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.353f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_SunDim[] = {
    { 12.000f, 12.000f, 4.000f },
};
constexpr PathOp kOps_SunMedium[] = {
    { PathOpKind::Move, 12.000f, 3.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 4.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 12.000f, 20.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 12.000f, 21.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 3.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 4.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 20.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 21.000f, 12.000f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 18.364f, 5.636f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 17.657f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 6.343f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 5.636f, 18.364f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 5.636f, 5.636f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 6.343f, 6.343f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Move, 17.657f, 17.657f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
    { PathOpKind::Line, 18.364f, 18.364f, 0.000f, 0.000f, 0.000f, 0.000f, false, false },
};
constexpr CircleDef kCircles_SunMedium[] = {
    { 12.000f, 12.000f, 4.000f },
};
constexpr IconDef kIconDefs[] = {
    { kOps_Mic, 6, kRects_Mic, 1, nullptr, 0 },
    { kOps_MicOff, 16, nullptr, 0, nullptr, 0 },
    { kOps_Touchpad, 4, kRects_Touchpad, 1, nullptr, 0 },
    { kOps_TouchpadOff, 17, nullptr, 0, nullptr, 0 },
    { kOps_Keyboard, 16, kRects_Keyboard, 1, nullptr, 0 },
    { kOps_KeyboardOff, 23, nullptr, 0, nullptr, 0 },
    { kOps_Lock, 4, kRects_Lock, 1, nullptr, 0 },
    { kOps_LockOpen, 3, kRects_LockOpen, 1, nullptr, 0 },
    { kOps_Gauge, 4, nullptr, 0, nullptr, 0 },
    { kOps_BatteryCharging, 18, nullptr, 0, nullptr, 0 },
    { kOps_Moon, 5, nullptr, 0, nullptr, 0 },
    { kOps_Usb, 17, nullptr, 0, kCircles_Usb, 2 },
    { kOps_Zap, 13, nullptr, 0, nullptr, 0 },
    { kOps_Laptop, 15, nullptr, 0, nullptr, 0 },
    { kOps_Power, 4, nullptr, 0, nullptr, 0 },
    { kOps_Cpu, 24, kRects_Cpu, 2, nullptr, 0 },
    { kOps_SlidersHorizontal, 18, nullptr, 0, nullptr, 0 },
    { nullptr, 0, nullptr, 0, kCircles_Ellipsis, 3 },
    { kOps_Info, 4, nullptr, 0, kCircles_Info, 1 },
    { kOps_Camera, 17, nullptr, 0, kCircles_Camera, 1 },
    { kOps_CameraOff, 20, nullptr, 0, nullptr, 0 },
    { kOps_Command, 9, nullptr, 0, nullptr, 0 },
    { kOps_ChevronDown, 3, nullptr, 0, nullptr, 0 },
    { kOps_TriangleAlert, 11, nullptr, 0, nullptr, 0 },
    { kOps_ArrowBigUpDash, 17, nullptr, 0, nullptr, 0 },
    { kOps_Hash, 8, nullptr, 0, nullptr, 0 },
    { kOps_Check, 3, nullptr, 0, nullptr, 0 },
    { nullptr, 0, nullptr, 0, kCircles_Circle, 1 },
    { kOps_CircleCheck, 3, nullptr, 0, kCircles_CircleCheck, 1 },
    { kOps_RefreshCw, 14, nullptr, 0, nullptr, 0 },
    { kOps_ExternalLink, 13, nullptr, 0, nullptr, 0 },
    { kOps_ArrowLeft, 5, nullptr, 0, nullptr, 0 },
    { kOps_ArrowRight, 5, nullptr, 0, nullptr, 0 },
    { kOps_Bell, 9, nullptr, 0, nullptr, 0 },
    { kOps_Minus, 2, nullptr, 0, nullptr, 0 },
    { nullptr, 0, kRects_Square, 1, nullptr, 0 },
    { kOps_Copy, 6, kRects_Copy, 1, nullptr, 0 },
    { kOps_X, 4, nullptr, 0, nullptr, 0 },
    { kOps_ChevronUp, 3, nullptr, 0, nullptr, 0 },
    { kOps_ChevronLeft, 3, nullptr, 0, nullptr, 0 },
    { kOps_ChevronRight, 3, nullptr, 0, nullptr, 0 },
    { kOps_Plus, 4, nullptr, 0, nullptr, 0 },
    { kOps_Trash2, 18, nullptr, 0, nullptr, 0 },
    { kOps_Play, 7, nullptr, 0, nullptr, 0 },
    { kOps_Monitor, 4, kRects_Monitor, 1, nullptr, 0 },
    { kOps_Settings, 13, nullptr, 0, kCircles_Settings, 1 },
    { kOps_Sun, 16, nullptr, 0, kCircles_Sun, 1 },
    { kOps_Fan, 11, nullptr, 0, nullptr, 0 },
    { kOps_Thermometer, 5, nullptr, 0, nullptr, 0 },
    { kOps_Save, 21, nullptr, 0, nullptr, 0 },
    { kOps_Folder, 13, nullptr, 0, nullptr, 0 },
    { kOps_FileText, 21, nullptr, 0, nullptr, 0 },
    { kOps_Download, 11, nullptr, 0, nullptr, 0 },
    { kOps_Upload, 11, nullptr, 0, nullptr, 0 },
    { kOps_RotateCcw, 7, nullptr, 0, nullptr, 0 },
    { kOps_Eye, 5, nullptr, 0, kCircles_Eye, 1 },
    { kOps_Image, 4, kRects_Image, 1, kCircles_Image, 1 },
    { kOps_Palette, 9, nullptr, 0, kCircles_Palette, 4 },
    { kOps_MemoryStick, 20, kRects_MemoryStick, 1, nullptr, 0 },
    { kOps_Activity, 10, nullptr, 0, nullptr, 0 },
    { kOps_Timer, 4, nullptr, 0, kCircles_Timer, 1 },
    { kOps_Clock, 3, nullptr, 0, kCircles_Clock, 1 },
    { kOps_Wifi, 8, nullptr, 0, nullptr, 0 },
    { kOps_ShieldAlert, 15, nullptr, 0, nullptr, 0 },
    { kOps_SunDim, 16, nullptr, 0, kCircles_SunDim, 1 },
    { kOps_SunMedium, 16, nullptr, 0, kCircles_SunMedium, 1 },
};
static_assert(sizeof(kIconDefs) / sizeof(kIconDefs[0]) == static_cast<size_t>(LucideIcon::Count), "LucideIcon count mismatch");

} // namespace

LucideIconRenderer::~LucideIconRenderer() {
    Release();
}

void LucideIconRenderer::Release() {
    for (auto& g : cached_) {
        if (g) {
            g->Release();
            g = nullptr;
        }
    }
    if (strokeStyle_) {
        strokeStyle_->Release();
        strokeStyle_ = nullptr;
    }
    factory_ = nullptr;
}

bool LucideIconRenderer::EnsureBuilt(ID2D1Factory* factory, size_t index) {
    if (!factory || index >= static_cast<size_t>(LucideIcon::Count)) return false;
    if (factory_ != factory) {
        Release();
        factory_ = factory;
    }
    if (!strokeStyle_) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        if (FAILED(factory_->CreateStrokeStyle(&props, nullptr, 0, &strokeStyle_))) {
            return false;
        }
    }
    if (cached_[index]) return true;

    const IconDef& def = kIconDefs[index];
    ID2D1Geometry* parts[16] = {};
    UINT32 partCount = 0;

    if (def.opCount > 0) {
        ID2D1PathGeometry* pg = nullptr;
        if (SUCCEEDED(factory_->CreatePathGeometry(&pg)) && pg) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(pg->Open(&sink)) && sink) {
                bool inFigure = false;
                for (uint16_t i = 0; i < def.opCount; ++i) {
                    const PathOp& op = def.ops[i];
                    switch (op.kind) {
                        case PathOpKind::Move:
                            if (inFigure) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                            sink->BeginFigure(D2D1::Point2F(op.a, op.b), D2D1_FIGURE_BEGIN_HOLLOW);
                            inFigure = true;
                            break;
                        case PathOpKind::Line:
                            if (inFigure) sink->AddLine(D2D1::Point2F(op.a, op.b));
                            break;
                        case PathOpKind::Bezier:
                            if (inFigure) sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(op.a, op.b), D2D1::Point2F(op.c, op.d), D2D1::Point2F(op.e, op.f)));
                            break;
                        case PathOpKind::Arc:
                            if (inFigure) {
                                sink->AddArc(D2D1::ArcSegment(
                                    D2D1::Point2F(op.a, op.b),
                                    D2D1::SizeF(op.c, op.d),
                                    op.e,
                                    op.flag2 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                    op.flag1 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                            }
                            break;
                        case PathOpKind::Close:
                            if (inFigure) {
                                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                                inFigure = false;
                            }
                            break;
                    }
                }
                if (inFigure) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();
                parts[partCount++] = pg;
            } else {
                pg->Release();
            }
        }
    }

    for (uint16_t i = 0; i < def.rectCount && partCount < 16; ++i) {
        const RectDef& r = def.rects[i];
        ID2D1RoundedRectangleGeometry* rg = nullptr;
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h), r.rx, r.ry);
        if (SUCCEEDED(factory_->CreateRoundedRectangleGeometry(rr, &rg)) && rg) {
            parts[partCount++] = rg;
        }
    }

    for (uint16_t i = 0; i < def.circleCount && partCount < 16; ++i) {
        const CircleDef& c = def.circles[i];
        ID2D1EllipseGeometry* eg = nullptr;
        if (SUCCEEDED(factory_->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(c.cx, c.cy), c.r, c.r), &eg)) && eg) {
            parts[partCount++] = eg;
        }
    }

    if (partCount == 0) return false;
    if (partCount == 1) {
        cached_[index] = parts[0];
        return true;
    }

    ID2D1GeometryGroup* group = nullptr;
    HRESULT hr = factory_->CreateGeometryGroup(D2D1_FILL_MODE_WINDING, parts, partCount, &group);
    for (UINT32 i = 0; i < partCount; ++i) parts[i]->Release();
    if (FAILED(hr) || !group) return false;
    cached_[index] = group;
    return true;
}

void LucideIconRenderer::Draw(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    LucideIcon icon,
    float left,
    float top,
    float sizeDip,
    ID2D1Brush* brush,
    float strokeDip) {
    if (!factory || !rt || !brush || sizeDip <= 0.0f) return;
    size_t idx = static_cast<size_t>(icon);
    if (!EnsureBuilt(factory, idx) || !cached_[idx]) return;

    D2D1::Matrix3x2F prevTx;
    rt->GetTransform(&prevTx);
    float s = sizeDip / 24.0f;
    D2D1::Matrix3x2F iconTx = D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(left, top);
    rt->SetTransform(iconTx * prevTx);
    rt->DrawGeometry(cached_[idx], brush, strokeDip / s, strokeStyle_);
    rt->SetTransform(prevTx);
}
