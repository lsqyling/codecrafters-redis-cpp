#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "command_utils.hpp"
#include "geo.hpp"
#include "resp.hpp"

namespace redis {

namespace {

bool valid_coordinates(double latitude, double longitude) noexcept {
    return latitude >= geo::kLatitudeMin && latitude <= geo::kLatitudeMax &&
           longitude >= geo::kLongitudeMin &&
           longitude <= geo::kLongitudeMax;
}

CommandResult invalid_coordinate_error(double latitude, double longitude) {
    if (latitude < geo::kLatitudeMin || latitude > geo::kLatitudeMax) {
        return fail(
            "ERR invalid latitude, must be between -85.05112878 and "
            "85.05112878");
    }
    if (longitude < geo::kLongitudeMin || longitude > geo::kLongitudeMax) {
        return fail("ERR invalid longitude, must be between -180 and 180");
    }
    return fail("ERR invalid longitude,latitude pair");
}

CommandResult cmd_geoadd(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 5 || ((args.size() - 2) % 3) != 0) {
        return wrong_args("geoadd");
    }

    struct Entry {
        double latitude;
        double longitude;
        std::string_view member;
    };
    std::vector<Entry> entries;
    entries.reserve((args.size() - 2) / 3);
    for (std::size_t i = 2; i + 2 < args.size(); i += 3) {
        const auto longitude = resp::parse_double(args[i]);
        const auto latitude = resp::parse_double(args[i + 1]);
        if (!longitude || !latitude ||
            !std::isfinite(*longitude) || !std::isfinite(*latitude)) {
            return fail("ERR invalid longitude,latitude pair");
        }
        if (!valid_coordinates(*latitude, *longitude)) {
            return invalid_coordinate_error(*latitude, *longitude);
        }
        entries.push_back(Entry{*latitude, *longitude, args[i + 2]});
    }

    auto zset_result = context.server.store.get_or_create_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    ZSet* zset = *zset_result;
    std::int64_t added = 0;
    for (const auto& entry : entries) {
        const auto score =
            static_cast<double>(geo::encode(entry.latitude, entry.longitude));
        if (zset->add(entry.member, score)) {
            ++added;
        }
    }
    context.server.store.touch(args[1]);
    resp::append_integer(context.response, added);
    return {};
}

CommandResult cmd_geopos(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 3) {
        return wrong_args("geopos");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    resp::append_array_header(context.response, args.size() - 2);
    for (std::size_t i = 2; i < args.size(); ++i) {
        const double* score =
            zset == nullptr ? nullptr : zset->score(args[i]);
        if (score == nullptr) {
            resp::append_null_array(context.response);
            continue;
        }
        const auto coordinates = geo::decode_score(*score);
        resp::append_array_header(context.response, 2);
        resp::append_bulk_string(
            context.response,
            format_double_fixed(coordinates.longitude, 10));
        resp::append_bulk_string(
            context.response,
            format_double_fixed(coordinates.latitude, 10));
    }
    return {};
}

double unit_scale(std::string_view unit) noexcept {
    if (ascii_iequals(unit, "km")) {
        return 1000.0;
    }
    if (ascii_iequals(unit, "mi")) {
        return 1609.344;
    }
    if (ascii_iequals(unit, "ft")) {
        return 0.3048;
    }
    return 1.0;
}

CommandResult cmd_geodist(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 4 && args.size() != 5) {
        return wrong_args("geodist");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    const double* first = zset == nullptr ? nullptr : zset->score(args[2]);
    const double* second = zset == nullptr ? nullptr : zset->score(args[3]);
    if (first == nullptr || second == nullptr) {
        resp::append_null_bulk_string(context.response);
        return {};
    }
    const double scale =
        args.size() == 5 ? unit_scale(args[4]) : 1.0;
    const double meters = geo::distance_from_scores(*first, *second);
    resp::append_bulk_string(
        context.response,
        format_double_fixed(meters / scale, 6));
    return {};
}

CommandResult cmd_geosearch(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 8) {
        return wrong_args("geosearch");
    }
    bool have_center = false;
    bool have_radius = false;
    double longitude = 0.0;
    double latitude = 0.0;
    double radius = 0.0;
    double radius_scale = 1.0;

    std::size_t pos = 2;
    while (pos < args.size()) {
        if (ascii_iequals(args[pos], "FROMLONLAT")) {
            if (pos + 2 >= args.size()) {
                return fail("ERR syntax error");
            }
            const auto lon = resp::parse_double(args[pos + 1]);
            const auto lat = resp::parse_double(args[pos + 2]);
            if (!lon || !lat) {
                return fail("ERR invalid longitude,latitude pair");
            }
            longitude = *lon;
            latitude = *lat;
            have_center = true;
            pos += 3;
        } else if (ascii_iequals(args[pos], "BYRADIUS")) {
            if (pos + 2 >= args.size()) {
                return fail("ERR syntax error");
            }
            const auto parsed_radius = resp::parse_double(args[pos + 1]);
            if (!parsed_radius || *parsed_radius < 0.0) {
                return fail("ERR invalid radius");
            }
            radius = *parsed_radius;
            radius_scale = unit_scale(args[pos + 2]);
            have_radius = true;
            pos += 3;
        } else {
            return fail("ERR syntax error");
        }
    }
    if (!have_center || !have_radius) {
        return fail("ERR syntax error");
    }
    if (!valid_coordinates(latitude, longitude)) {
        return invalid_coordinate_error(latitude, longitude);
    }

    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    const double radius_meters = radius * radius_scale;
    const auto center = geo::decode_query(latitude, longitude);

    std::vector<std::string_view> matches;
    if (zset != nullptr) {
        for (const auto& member : zset->ordered()) {
            const auto coordinates = geo::decode_score(member.score);
            if (geo::distance(center, coordinates) <= radius_meters) {
                matches.push_back(member.name);
            }
        }
    }
    resp::append_array_header(context.response, matches.size());
    for (const auto matched : matches) {
        resp::append_bulk_string(context.response, matched);
    }
    return {};
}

}  // namespace

void register_geo_commands(CommandMap& commands) {
    commands.emplace("GEOADD", CommandSpec{"GEOADD", cmd_geoadd, nullptr, true});
    commands.emplace("GEOPOS", CommandSpec{"GEOPOS", cmd_geopos, nullptr, false});
    commands.emplace("GEODIST",
                     CommandSpec{"GEODIST", cmd_geodist, nullptr, false});
    commands.emplace("GEOSEARCH",
                     CommandSpec{"GEOSEARCH", cmd_geosearch, nullptr, false});
}

}  // namespace redis
