#include "geo.hpp"

#include <cmath>

namespace redis::geo {

namespace {

constexpr double kLatitudeScale = kLatitudeMax - kLatitudeMin;
constexpr double kLongitudeScale = kLongitudeMax - kLongitudeMin;
constexpr double kGridSize = 1 << 26;

std::uint64_t spread_bits(std::uint64_t value) noexcept {
    value = (value | (value << 16U)) & 0x0000FFFF0000FFFFULL;
    value = (value | (value << 8U)) & 0x00FF00FF00FF00FFULL;
    value = (value | (value << 4U)) & 0x0F0F0F0F0F0F0F0FULL;
    value = (value | (value << 2U)) & 0x3333333333333333ULL;
    value = (value | (value << 1U)) & 0x5555555555555555ULL;
    return value;
}

std::uint64_t compact_bits(std::uint64_t value) noexcept {
    value &= 0x5555555555555555ULL;
    value = (value | (value >> 1U)) & 0x3333333333333333ULL;
    value = (value | (value >> 2U)) & 0x0F0F0F0F0F0F0F0FULL;
    value = (value | (value >> 4U)) & 0x00FF00FF00FF00FFULL;
    value = (value | (value >> 8U)) & 0x0000FFFF0000FFFFULL;
    value = (value | (value >> 16U)) & 0x00000000FFFFFFFFULL;
    return value;
}

double degrees_to_radians(double degrees) noexcept {
    return degrees * 3.14159265358979323846 / 180.0;
}

}  // namespace

std::uint64_t encode(double latitude, double longitude) noexcept {
    double latitude_offset = (latitude - kLatitudeMin) / kLatitudeScale;
    double longitude_offset = (longitude - kLongitudeMin) / kLongitudeScale;
    latitude_offset *= kGridSize;
    longitude_offset *= kGridSize;
    const auto x = static_cast<std::uint64_t>(latitude_offset);
    const auto y = static_cast<std::uint64_t>(longitude_offset);
    return spread_bits(x) | (spread_bits(y) << 1U);
}

Coordinates decode(std::uint64_t geohash) noexcept {
    std::uint64_t y = geohash >> 1U;
    const std::uint64_t x = compact_bits(geohash);
    y = compact_bits(y);

    const auto latitude_number = static_cast<std::uint32_t>(x);
    const auto longitude_number = static_cast<std::uint32_t>(y);
    const double latitude_min =
        kLatitudeMin + kLatitudeScale *
                           (static_cast<double>(latitude_number) / kGridSize);
    const double latitude_max =
        kLatitudeMin +
        kLatitudeScale * (static_cast<double>(latitude_number + 1U) / kGridSize);
    const double longitude_min =
        kLongitudeMin + kLongitudeScale *
                            (static_cast<double>(longitude_number) / kGridSize);
    const double longitude_max =
        kLongitudeMin + kLongitudeScale *
                            (static_cast<double>(longitude_number + 1U) / kGridSize);
    return Coordinates{(latitude_min + latitude_max) / 2.0,
                       (longitude_min + longitude_max) / 2.0};
}

Coordinates decode_score(double score) noexcept {
    return decode(static_cast<std::uint64_t>(score));
}

Coordinates decode_query(double latitude, double longitude) noexcept {
    return decode(encode(latitude, longitude));
}

double distance(Coordinates first, Coordinates second) noexcept {
    const double lat1 = degrees_to_radians(first.latitude);
    const double lat2 = degrees_to_radians(second.latitude);
    const double lon1 = degrees_to_radians(first.longitude);
    const double lon2 = degrees_to_radians(second.longitude);
    const double v = std::sin((lon2 - lon1) / 2.0);
    const double u = std::sin((lat2 - lat1) / 2.0);
    const double a =
        u * u + std::cos(lat1) * std::cos(lat2) * v * v;
    return 2.0 * kEarthRadiusMeters * std::asin(std::sqrt(a));
}

double distance_from_scores(double first, double second) noexcept {
    return distance(decode_score(first), decode_score(second));
}

}  // namespace redis::geo
