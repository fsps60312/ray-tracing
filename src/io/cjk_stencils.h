#pragma once

#include <span>

namespace rt::cjk {

// Original geometric sans-serif (黑體) vector stroke segments in normalized [0..1]x[0..1]
// glyph space (x=0 left, x=1 right, y=0 top, y=1 bottom). Marked static constexpr for
// GCC 11 DWARF+ASan safety and zero external font dependencies.
struct Stroke {
    float x0, y0, x1, y1;
};

// 慢 (Slow)
static constexpr Stroke kSlow[] = {
    // Left heart radical (忄)
    {0.17f, 0.08f, 0.17f, 0.94f},
    {0.07f, 0.30f, 0.11f, 0.50f},
    {0.23f, 0.27f, 0.29f, 0.40f},
    // Right top 日
    {0.40f, 0.09f, 0.86f, 0.09f},
    {0.40f, 0.09f, 0.40f, 0.35f},
    {0.86f, 0.09f, 0.86f, 0.35f},
    {0.40f, 0.22f, 0.86f, 0.22f},
    {0.40f, 0.35f, 0.86f, 0.35f},
    // Middle 罒
    {0.34f, 0.45f, 0.92f, 0.45f},
    {0.34f, 0.45f, 0.37f, 0.62f},
    {0.52f, 0.45f, 0.52f, 0.62f},
    {0.72f, 0.45f, 0.72f, 0.62f},
    {0.92f, 0.45f, 0.89f, 0.62f},
    {0.37f, 0.62f, 0.89f, 0.62f},
    // Bottom 又
    {0.38f, 0.72f, 0.84f, 0.72f},
    {0.84f, 0.72f, 0.34f, 0.95f},
    {0.43f, 0.75f, 0.91f, 0.95f},
};

// 禁 (No / Prohibited)
static constexpr Stroke kJin[] = {
    // Top-left 木
    {0.10f, 0.22f, 0.44f, 0.22f},
    {0.27f, 0.06f, 0.27f, 0.50f},
    {0.27f, 0.23f, 0.09f, 0.45f},
    {0.27f, 0.23f, 0.42f, 0.39f},
    // Top-right 木
    {0.54f, 0.22f, 0.90f, 0.22f},
    {0.71f, 0.06f, 0.71f, 0.50f},
    {0.71f, 0.23f, 0.55f, 0.42f},
    {0.71f, 0.23f, 0.91f, 0.46f},
    // Bottom 示
    {0.25f, 0.55f, 0.75f, 0.55f},
    {0.12f, 0.69f, 0.88f, 0.69f},
    {0.50f, 0.69f, 0.50f, 0.95f},
    {0.32f, 0.78f, 0.14f, 0.93f},
    {0.68f, 0.78f, 0.86f, 0.93f},
};

// 行 (Go / Travel)
static constexpr Stroke kXing[] = {
    // Left 彳
    {0.34f, 0.09f, 0.10f, 0.31f},
    {0.36f, 0.32f, 0.09f, 0.59f},
    {0.25f, 0.45f, 0.25f, 0.94f},
    // Right side
    {0.46f, 0.16f, 0.87f, 0.16f},
    {0.41f, 0.41f, 0.92f, 0.41f},
    {0.71f, 0.41f, 0.71f, 0.94f},
    {0.71f, 0.94f, 0.56f, 0.89f},
};

// 機 (Motor / Machine)
static constexpr Stroke kJi[] = {
    // Left 木
    {0.07f, 0.28f, 0.34f, 0.28f},
    {0.21f, 0.07f, 0.21f, 0.94f},
    {0.21f, 0.29f, 0.06f, 0.69f},
    {0.21f, 0.31f, 0.33f, 0.52f},
    // Right top twin 幺
    {0.46f, 0.08f, 0.37f, 0.22f},
    {0.37f, 0.22f, 0.48f, 0.22f},
    {0.49f, 0.16f, 0.38f, 0.39f},
    {0.38f, 0.39f, 0.51f, 0.37f},
    {0.83f, 0.08f, 0.74f, 0.22f},
    {0.74f, 0.22f, 0.85f, 0.22f},
    {0.86f, 0.16f, 0.74f, 0.39f},
    {0.74f, 0.39f, 0.88f, 0.37f},
    // Middle cross bar + 戈
    {0.35f, 0.54f, 0.93f, 0.54f},
    {0.58f, 0.06f, 0.70f, 0.68f},
    {0.70f, 0.68f, 0.86f, 0.93f},
    {0.86f, 0.93f, 0.93f, 0.81f},
    {0.83f, 0.63f, 0.54f, 0.92f},
    {0.46f, 0.55f, 0.36f, 0.89f},
    {0.45f, 0.69f, 0.58f, 0.84f},
};

// 車 (Vehicle)
static constexpr Stroke kChe[] = {
    {0.18f, 0.16f, 0.82f, 0.16f},
    // Middle 日 box
    {0.21f, 0.31f, 0.79f, 0.31f},
    {0.21f, 0.31f, 0.21f, 0.63f},
    {0.79f, 0.31f, 0.79f, 0.63f},
    {0.21f, 0.47f, 0.79f, 0.47f},
    {0.21f, 0.63f, 0.79f, 0.63f},
    // Bottom wide horizontal
    {0.11f, 0.79f, 0.89f, 0.79f},
    // Center vertical spine
    {0.50f, 0.05f, 0.50f, 0.95f},
};

// 公 (Public / Bus)
static constexpr Stroke kGong[] = {
    // Top 八
    {0.38f, 0.10f, 0.11f, 0.46f},
    {0.62f, 0.10f, 0.89f, 0.46f},
    // Bottom 厶
    {0.50f, 0.42f, 0.21f, 0.89f},
    {0.21f, 0.89f, 0.81f, 0.85f},
    {0.68f, 0.66f, 0.87f, 0.92f},
};

// 停 (Stop)
static constexpr Stroke kTing[] = {
    // Left 亻
    {0.28f, 0.09f, 0.09f, 0.46f},
    {0.22f, 0.29f, 0.22f, 0.94f},
    // Right 亭: top dot + bar
    {0.61f, 0.06f, 0.64f, 0.16f},
    {0.35f, 0.17f, 0.90f, 0.17f},
    // 口
    {0.44f, 0.27f, 0.81f, 0.27f},
    {0.44f, 0.27f, 0.44f, 0.43f},
    {0.81f, 0.27f, 0.81f, 0.43f},
    {0.44f, 0.43f, 0.81f, 0.43f},
    // 冖 cover
    {0.35f, 0.53f, 0.90f, 0.53f},
    {0.35f, 0.53f, 0.35f, 0.66f},
    {0.90f, 0.53f, 0.90f, 0.66f},
    // 丁
    {0.41f, 0.65f, 0.85f, 0.65f},
    {0.63f, 0.65f, 0.63f, 0.94f},
    {0.63f, 0.94f, 0.49f, 0.89f},
};

// 靠 (Along / Curbside)
static constexpr Stroke kKao[] = {
    // Top 告
    {0.33f, 0.07f, 0.20f, 0.26f},
    {0.27f, 0.16f, 0.78f, 0.16f},
    {0.50f, 0.05f, 0.50f, 0.30f},
    {0.14f, 0.30f, 0.86f, 0.30f},
    {0.30f, 0.38f, 0.70f, 0.38f},
    {0.30f, 0.38f, 0.30f, 0.52f},
    {0.70f, 0.38f, 0.70f, 0.52f},
    {0.30f, 0.52f, 0.70f, 0.52f},
    // Bottom 非
    {0.41f, 0.57f, 0.41f, 0.95f},
    {0.14f, 0.64f, 0.41f, 0.64f},
    {0.16f, 0.76f, 0.41f, 0.76f},
    {0.12f, 0.89f, 0.41f, 0.89f},
    {0.59f, 0.57f, 0.59f, 0.95f},
    {0.59f, 0.64f, 0.86f, 0.64f},
    {0.59f, 0.76f, 0.84f, 0.76f},
    {0.59f, 0.89f, 0.88f, 0.89f},
};

// 區 (Zone)
static constexpr Stroke kQu[] = {
    // Outer 匚 frame
    {0.14f, 0.11f, 0.89f, 0.11f},
    {0.14f, 0.11f, 0.14f, 0.90f},
    {0.14f, 0.90f, 0.90f, 0.90f},
    // Inner top 口
    {0.37f, 0.24f, 0.75f, 0.24f},
    {0.37f, 0.24f, 0.37f, 0.46f},
    {0.75f, 0.24f, 0.75f, 0.46f},
    {0.37f, 0.46f, 0.75f, 0.46f},
    // Inner bottom-left 口
    {0.28f, 0.56f, 0.51f, 0.56f},
    {0.28f, 0.56f, 0.28f, 0.79f},
    {0.51f, 0.56f, 0.51f, 0.79f},
    {0.28f, 0.79f, 0.51f, 0.79f},
    // Inner bottom-right 口
    {0.61f, 0.56f, 0.84f, 0.56f},
    {0.61f, 0.56f, 0.61f, 0.79f},
    {0.84f, 0.56f, 0.84f, 0.79f},
    {0.61f, 0.79f, 0.84f, 0.79f},
};

inline constexpr std::span<const Stroke> kGlyphSlow = kSlow;
inline constexpr std::span<const Stroke> kNoMotoChars[4] = {kJin, kXing, kJi, kChe};
inline constexpr std::span<const Stroke> kBusStopChars[5] = {kGong, kChe, kTing, kKao, kQu};

} // namespace rt::cjk
