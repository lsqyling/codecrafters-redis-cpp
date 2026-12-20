#pragma once

#include <cstdint>

namespace redis::geo {

constexpr double kLatitudeMin = -85.05112878;
constexpr double kLatitudeMax = 85.05112878;
constexpr double kLongitudeMin = -180.0;
constexpr double kLongitudeMax = 180.0;
constexpr double kEarthRadiusMeters = 6372797.560856;

struct Coordinates {
    double latitude;
    double longitude;
};

[[nodiscard]] std::uint64_t encode(double latitude, double longitude) noexcept;
[[nodiscard]] Coordinates decode(std::uint64_t geohash) noexcept;
[[nodiscard]] Coordinates decode_score(double score) noexcept;
// Redis computes distances between the centers of the decoded geohash cells.
[[nodiscard]] Coordinates decode_query(double latitude, double longitude) noexcept;
[[nodiscard]] double distance(Coordinates first, Coordinates second) noexcept;
[[nodiscard]] double distance_from_scores(double first, double second) noexcept;

}  // namespace redis::geo
