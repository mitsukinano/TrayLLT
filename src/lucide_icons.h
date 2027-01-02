#pragma once

#include <d2d1.h>
#include <cstdint>

enum class LucideIcon : uint8_t {
    Mic,
    MicOff,
    Touchpad,
    TouchpadOff,
    Keyboard,
    KeyboardOff,
    Lock,
    LockOpen,
    Gauge,
    BatteryCharging,
    Moon,
    Usb,
    Zap,
    Laptop,
    Power,
    Cpu,
    SlidersHorizontal,
    Ellipsis,
    Info,
    Camera,
    CameraOff,
    Command,
    ChevronDown,
    TriangleAlert,
    ArrowBigUpDash,
    Hash,
    Check,
    Circle,
    CircleCheck,
    RefreshCw,
    ExternalLink,
    ArrowLeft,
    ArrowRight,
    Bell,
    // ---- Vantless additions (official lucide-static paths; append-only) ----
    Minus, Square, Copy, X, ChevronUp, ChevronLeft, ChevronRight, Plus, Trash2, Play,
    Monitor, Settings, Sun, Fan, Thermometer, Save, Folder, FileText, Download, Upload,
    RotateCcw, Eye, Image, Palette, MemoryStick, Activity, Timer, Clock, Wifi, ShieldAlert,
    SunDim, SunMedium,
    Count
};

class LucideIconRenderer {
public:
    LucideIconRenderer() = default;
    ~LucideIconRenderer();

    LucideIconRenderer(const LucideIconRenderer&) = delete;
    LucideIconRenderer& operator=(const LucideIconRenderer&) = delete;

    void Release();
    void Draw(
        ID2D1Factory* factory,
        ID2D1RenderTarget* rt,
        LucideIcon icon,
        float left,
        float top,
        float sizeDip,
        ID2D1Brush* brush,
        float strokeDip = 1.5f);

private:
    bool EnsureBuilt(ID2D1Factory* factory, size_t index);

    ID2D1Factory* factory_ = nullptr;
    ID2D1StrokeStyle* strokeStyle_ = nullptr;
    ID2D1Geometry* cached_[static_cast<size_t>(LucideIcon::Count)] = {};
};
