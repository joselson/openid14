#pragma once

#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <iterator>

// How a fader's travel maps to decibels, and how pan splits a level.
namespace taper {

// Anything at or below this is sent as silence.
constexpr double Floor = -90.0;
constexpr double Silence = -128.0;

struct Point {
    double position, db;
};
// Four fifths of the travel covers -40 to 0 dB, where levels are audible.
inline constexpr Point curve[] = {{0.0, Floor}, {0.05, -65}, {0.2, -40}, {0.5, -20}, {0.75, -10}, {1.0, 0}};

inline double toDb(double position) {
    if (!(position > 0.0)) // also catches NaN
        return Silence;
    if (position >= 1.0)
        return 0.0;
    for (size_t i = 1; i < std::size(curve); ++i) {
        const Point a = curve[i - 1], b = curve[i];
        if (position <= b.position)
            return a.db + (position - a.position) / (b.position - a.position) * (b.db - a.db);
    }
    return 0.0;
}

inline double toPosition(double db) {
    if (!(db > Floor))
        return 0.0;
    if (db >= 0.0)
        return 1.0;
    for (size_t i = 1; i < std::size(curve); ++i) {
        const Point a = curve[i - 1], b = curve[i];
        if (db <= b.db)
            return a.position + (db - a.db) / (b.db - a.db) * (b.position - a.position);
    }
    return 1.0;
}

// Signed 1/256 dB, as the interface wants it. The top is one step under 0 dB,
// so nothing can ever ask the interface for a boost.
inline qint16 toRaw(double db) {
    if (!(db > Floor))
        return -32768;
    return qint16(std::min(-1L, std::lrint(db * 256.0)));
}

// Balance: the centre leaves both sides at the level, and moving towards one
// side only turns the other one down. side is 0 for left and 1 for right.
inline double panned(double db, double pan, int side) {
    const double away = side == 0 ? pan : -pan;
    if (!(db > Floor) || away >= 1.0)
        return Silence;
    return away > 0.0 ? db + 20.0 * std::log10(1.0 - away) : db;
}

} // namespace taper
