/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_content.h"

#include "mini_json.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace app {
namespace {

constexpr std::string_view kHttpUserAgent =
    "DaliCam-AutoBot/1.0 (github.com/Coreymillia/DaliCam)";
constexpr std::string_view kWikiRandomSummary =
    "https://en.wikipedia.org/api/rest_v1/page/random/summary";
constexpr std::string_view kWikiSummaryPrefix =
    "https://en.wikipedia.org/api/rest_v1/page/summary/";
constexpr std::string_view kJokeUrl = "https://icanhazdadjoke.com/";
constexpr std::string_view kQuoteUrl = "https://zenquotes.io/api/random";
constexpr std::string_view kNwsPointsPrefix = "https://api.weather.gov/points/";
constexpr std::string_view kNwsAlertsPrefix =
    "https://api.weather.gov/alerts/active?point=";

std::mt19937& rng() {
    static std::mt19937 engine([] {
        std::random_device device;
        const auto seed = (static_cast<std::uint64_t>(device()) << 32) ^
                          static_cast<std::uint64_t>(std::time(nullptr));
        return static_cast<std::mt19937::result_type>(seed);
    }());
    return engine;
}

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string shell_quote(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('\'');
    for (const char character : value) {
        if (character == '\'') {
            quoted.append("'\\''");
        }
        else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

std::string read_text_file(const std::filesystem::path& path, std::size_t max_chars = 0) {
    std::ifstream input(path);
    if (!input) {
        return {};
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    auto text = stream.str();
    if (max_chars > 0 && text.size() > max_chars) {
        text.resize(max_chars);
        text.append("...");
    }
    return text;
}

std::string clean_text(std::string_view raw, std::size_t max_chars) {
    std::string output;
    output.reserve(raw.size());
    bool last_space = true;
    for (const char ch : raw) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte >= 127) {
            continue;
        }
        if (byte == '\n' || byte == '\r' || byte == '\t' || byte == ' ') {
            if (!last_space) {
                output.push_back(' ');
                last_space = true;
            }
            continue;
        }
        if (byte < 32) {
            continue;
        }
        output.push_back(ch);
        last_space = false;
    }
    output = trim_copy(std::move(output));
    if (max_chars > 0 && output.size() > max_chars) {
        std::size_t cut = std::string::npos;
        for (std::size_t index = max_chars - 1; index > max_chars / 2; --index) {
            const char ch = output[index];
            if (ch == '.' || ch == '!' || ch == '?') {
                cut = index + 1;
                break;
            }
        }
        if (cut == std::string::npos) {
            for (std::size_t index = max_chars; index > max_chars / 2; --index) {
                if (output[index] == ' ') {
                    cut = index;
                    break;
                }
            }
        }
        if (cut == std::string::npos) {
            cut = max_chars;
        }
        output = trim_copy(output.substr(0, cut));
    }
    return output;
}

std::string url_encode(std::string_view input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string output;
    output.reserve(input.size() + 8);
    for (const unsigned char ch : input) {
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            output.push_back(static_cast<char>(ch));
        }
        else if (ch == ' ') {
            output.append("%20");
        }
        else {
            output.push_back('%');
            output.push_back(kHex[ch >> 4]);
            output.push_back(kHex[ch & 15]);
        }
    }
    return output;
}

bool http_get_json(std::string_view url,
                   std::string_view accept,
                   const std::filesystem::path& temp_dir,
                   mini_json::Value& parsed,
                   int& http_code,
                   std::string& error) {
    error.clear();
    http_code = 0;
    std::error_code fs_error;
    std::filesystem::create_directories(temp_dir, fs_error);
    const auto response_path = temp_dir / "autobot-http-response.json";
    const auto error_path = temp_dir / "autobot-http-error.txt";
    const auto code_path = temp_dir / "autobot-http-code.txt";
    for (const auto& path : {response_path, error_path, code_path}) {
        std::filesystem::remove(path, fs_error);
    }

    std::string command = "curl --location --silent --show-error --max-time 20 ";
    command += "--header " + shell_quote(std::string("User-Agent: ") + std::string(kHttpUserAgent));
    command += " --header " + shell_quote(std::string("Accept: ") + std::string(accept));
    command += " --output " + shell_quote(response_path.string());
    command += " " + shell_quote(url);
    command += " --write-out '%{http_code}' > " + shell_quote(code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    const int exit_code = std::system(command.c_str());
    const auto code_text = trim_copy(read_text_file(code_path, 16));
    try {
        if (!code_text.empty()) {
            http_code = std::stoi(code_text);
        }
    }
    catch (...) {
        http_code = 0;
    }
    if (exit_code != 0 || http_code <= 0) {
        std::string detail = trim_copy(read_text_file(error_path, 200));
        if (detail.empty()) {
            detail = "HTTP request failed";
        }
        error = detail;
        return false;
    }
    if (http_code != 200) {
        error = "HTTP " + std::to_string(http_code);
        return false;
    }
    const auto payload = read_text_file(response_path);
    if (payload.empty()) {
        error = "empty response";
        return false;
    }
    const auto value = mini_json::parse(payload);
    if (!value) {
        error = "JSON parse failed";
        return false;
    }
    parsed = *value;
    return true;
}

bool fetch_wiki_summary(std::string_view url,
                        const std::filesystem::path& temp_dir,
                        AutoBotContentItem& item,
                        std::string& error) {
    mini_json::Value doc;
    int http_code = 0;
    if (!http_get_json(url, "application/json", temp_dir, doc, http_code, error)) {
        return false;
    }
    item.kind = "wiki";
    item.title = clean_text(doc.find("title") ? doc.find("title")->as_string() : "", 90);
    item.author = clean_text(doc.find("description") ? doc.find("description")->as_string() : "", 120);
    item.text = clean_text(doc.find("extract") ? doc.find("extract")->as_string() : "", 560);
    if (const auto* urls = doc.find("content_urls")) {
        if (const auto* desktop = urls->find("desktop")) {
            if (const auto* page = desktop->find("page")) {
                item.url = clean_text(page->as_string(), 160);
            }
        }
    }
    if (item.title.empty() || item.text.empty()) {
        error = "article summary empty";
        return false;
    }
    return true;
}

bool fetch_wiki(const std::filesystem::path& temp_dir,
                AutoBotContentItem& item,
                std::string& error) {
    return fetch_wiki_summary(kWikiRandomSummary, temp_dir, item, error);
}

bool fetch_joke(const std::filesystem::path& temp_dir,
                AutoBotContentItem& item,
                std::string& error) {
    mini_json::Value doc;
    int http_code = 0;
    if (!http_get_json(kJokeUrl, "application/json", temp_dir, doc, http_code, error)) {
        return false;
    }
    const auto joke = clean_text(doc.find("joke") ? doc.find("joke")->as_string() : "", 320);
    if (joke.empty()) {
        error = "joke empty";
        return false;
    }
    item.kind = "jokes";
    item.title = "Dad joke";
    item.text = joke;
    item.author = "icanhazdadjoke.com";
    return true;
}

void fetch_author_info(std::string_view author,
                       const std::filesystem::path& temp_dir,
                       AutoBotContentItem& item) {
    item.author_info.clear();
    if (author.empty()) {
        return;
    }
    const auto lower = lowercase(std::string(author));
    if (lower == "unknown" || lower == "anonymous" || lower == "unknown author") {
        return;
    }
    const std::string url = std::string(kWikiSummaryPrefix) + url_encode(author);
    mini_json::Value doc;
    int http_code = 0;
    std::string error;
    if (!http_get_json(url, "application/json", temp_dir, doc, http_code, error)) {
        return;
    }
    std::string info;
    const auto description = clean_text(doc.find("description") ? doc.find("description")->as_string() : "", 100);
    const auto extract = clean_text(doc.find("extract") ? doc.find("extract")->as_string() : "", 260);
    if (!description.empty()) {
        info = description;
        info += ". ";
    }
    info += extract;
    item.author_info = clean_text(info, 280);
}

bool fetch_quote(const std::filesystem::path& temp_dir,
                 AutoBotContentItem& item,
                 std::string& error) {
    mini_json::Value doc;
    int http_code = 0;
    if (!http_get_json(kQuoteUrl, "application/json", temp_dir, doc, http_code, error)) {
        return false;
    }
    const auto* first = doc.at(0);
    if (!first) {
        error = "quote list empty";
        return false;
    }
    const auto quote = clean_text(first->find("q") ? first->find("q")->as_string() : "", 340);
    auto author = clean_text(first->find("a") ? first->find("a")->as_string() : "", 60);
    if (quote.empty()) {
        error = "quote empty";
        return false;
    }
    if (author.empty()) {
        author = "Unknown";
    }
    item.kind = "quotes";
    item.title = "Quote";
    item.text = quote;
    item.author = author;
    fetch_author_info(author, temp_dir, item);
    return true;
}

std::string icon_kind_for(std::string short_forecast, bool day) {
    short_forecast = lowercase(std::move(short_forecast));
    const auto has = [&](const char* needle) {
        return short_forecast.find(needle) != std::string::npos;
    };
    if (has("thunder") || has("t-storm") || has("storm")) {
        return "storm";
    }
    if (has("snow") || has("flurr") || has("sleet") || has("ice") || has("freez")) {
        return "snow";
    }
    if (has("rain") || has("shower") || has("drizzle")) {
        return "rain";
    }
    if (has("fog") || has("mist") || has("haze") || has("smoke")) {
        return "fog";
    }
    if (has("wind") || has("breez") || has("gust")) {
        return "wind";
    }
    if (has("partly") || has("mostly sunny") || has("mostly clear") ||
        has("few") || has("scattered")) {
        return "partly";
    }
    if (has("cloud") || has("overcast")) {
        return "cloud";
    }
    if (has("sunny") || has("clear") || has("fair")) {
        return day ? "sun" : "moon";
    }
    return day ? "sun" : "moon";
}

bool parse_coordinates(std::string_view latitude,
                       std::string_view longitude,
                       float& lat,
                       float& lon,
                       std::string& lat_text,
                       std::string& lon_text,
                       std::string& error) {
    if (latitude.empty() || longitude.empty()) {
        error = "Set GPS in settings";
        return false;
    }
    if (!parseAutoBotCoordinate(latitude, -90.0f, 90.0f, lat_text) ||
        !parseAutoBotCoordinate(longitude, -180.0f, 180.0f, lon_text)) {
        error = "invalid GPS coordinates";
        return false;
    }
    lat = std::strtof(lat_text.c_str(), nullptr);
    lon = std::strtof(lon_text.c_str(), nullptr);
    return true;
}

std::string format_coordinate(float value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4) << value;
    return out.str();
}

} // namespace

std::string resolve_autobot_content_source(std::string_view configured,
                                           std::uint32_t requests_per_day,
                                           std::uint32_t nws_mix_per_day,
                                           AutoBotMixOptions options) {
    const auto normalized = lowercase(trim_copy(std::string(configured)));
    if (normalized != "mix") {
        if (std::find(kAutoBotContentSourceIds.begin(),
                      kAutoBotContentSourceIds.end(),
                      normalized) != kAutoBotContentSourceIds.end()) {
            return normalized;
        }
        return "chatbot";
    }

    const bool deck_enabled[4] = {
        options.chatbot,
        options.wiki,
        options.jokes,
        options.quotes,
    };
    std::uint8_t mask = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        if (deck_enabled[index]) {
            mask = static_cast<std::uint8_t>(mask | (1U << index));
        }
    }
    if (mask == 0 && !options.nws) {
        return "chatbot";
    }

    const std::uint32_t budget = std::max<std::uint32_t>(1, requests_per_day);
    static std::uint32_t nws_accum = 0;
    static std::uint32_t last_budget = 0;
    static std::uint32_t last_nws = 255;
    static bool last_nws_enabled = false;
    if (!options.nws || nws_mix_per_day == 0) {
        last_nws = nws_mix_per_day;
        last_nws_enabled = false;
        nws_accum = 0;
    }
    else {
        if (budget != last_budget || nws_mix_per_day != last_nws || !last_nws_enabled) {
            last_budget = budget;
            last_nws = nws_mix_per_day;
            last_nws_enabled = true;
            nws_accum = budget / 2;
        }
        nws_accum += nws_mix_per_day;
        if (nws_accum >= budget) {
            nws_accum -= budget;
            return "nws";
        }
    }

    if (mask == 0) {
        return (options.nws && nws_mix_per_day > 0) ? "nws" : "chatbot";
    }

    static std::array<std::uint8_t, 4> deck = {{0, 0, 0, 0}};
    static std::size_t deck_size = 0;
    static std::size_t pos = 0;
    static int last_pick = -1;
    static std::uint8_t last_mask = 0xFF;
    if (mask != last_mask) {
        last_mask = mask;
        deck_size = 0;
        pos = 0;
        last_pick = -1;
    }
    if (pos >= deck_size) {
        deck_size = 0;
        for (std::size_t index = 0; index < 4; ++index) {
            if ((mask & static_cast<std::uint8_t>(1U << index)) != 0) {
                deck[deck_size++] = static_cast<std::uint8_t>(index);
            }
        }
        std::shuffle(deck.begin(), deck.begin() + static_cast<std::ptrdiff_t>(deck_size), rng());
        if (deck_size > 1 && static_cast<int>(deck[0]) == last_pick) {
            std::swap(deck[0], deck[1]);
        }
        pos = 0;
    }
    const int pick = deck[pos++];
    last_pick = pick;
    return std::string(kAutoBotContentSourceIds[static_cast<std::size_t>(pick)]);
}

bool fetch_autobot_content(std::string_view source,
                           const std::filesystem::path& temp_dir,
                           AutoBotContentItem& item,
                           std::string& error) {
    item = AutoBotContentItem{};
    error.clear();
    const auto normalized = lowercase(trim_copy(std::string(source)));
    if (normalized == "wiki") {
        return fetch_wiki(temp_dir, item, error);
    }
    if (normalized == "jokes") {
        return fetch_joke(temp_dir, item, error);
    }
    if (normalized == "quotes") {
        return fetch_quote(temp_dir, item, error);
    }
    error = "not a fetchable source";
    return false;
}

std::string autobot_content_prompt_block(const AutoBotContentItem& item) {
    std::string prompt;
    prompt.reserve(800);
    if (item.kind == "wiki") {
        prompt += "A random Wikipedia article has surfaced:\n";
        prompt += "Title: " + clean_text(item.title, 90) + "\n";
        if (!item.author.empty()) {
            prompt += "Description: " + clean_text(item.author, 120) + "\n";
        }
        prompt += "Extract: " + clean_text(item.text, 560) + "\n";
    }
    else if (item.kind == "jokes") {
        prompt += "A random dad joke has surfaced:\n";
        prompt += "Joke: " + clean_text(item.text, 320) + "\n";
    }
    else if (item.kind == "quotes") {
        prompt += "A random quotation has surfaced:\n";
        prompt += "Quote: " + clean_text(item.text, 340) + "\n";
        prompt += "Author: " + clean_text(item.author, 60) + "\n";
        if (!item.author_info.empty()) {
            prompt += "About the author: " + clean_text(item.author_info, 280) + "\n";
        }
    }
    return prompt;
}

std::string autobot_weather_prompt_block(const platform::autobot::WeatherCache& weather) {
    std::string prompt;
    prompt.reserve(420);
    prompt += "The current local NWS forecast has surfaced:\n";
    prompt += "Period: " + clean_text(weather.period_name, 60) + "\n";
    prompt += "Conditions: " + clean_text(weather.short_forecast, 80) + "\n";
    if (!weather.temperature.empty()) {
        prompt += "Temperature: " + clean_text(weather.temperature, 20) + "\n";
    }
    if (!weather.wind.empty()) {
        prompt += "Wind: " + clean_text(weather.wind, 40) + "\n";
    }
    if (!weather.next_name.empty()) {
        prompt += "Next period: " + clean_text(weather.next_name, 40) + ", " +
                  clean_text(weather.next_short, 80);
        if (!weather.next_temperature.empty()) {
            prompt += ", " + clean_text(weather.next_temperature, 20);
        }
        prompt += "\n";
    }
    if (weather.has_alerts && !weather.alert_summary.empty()) {
        prompt += "Active weather alerts nearby: " + clean_text(weather.alert_summary, 190) + "\n";
    }
    else {
        prompt += "Active weather alerts nearby: none.\n";
    }
    return prompt;
}

bool fetch_autobot_nws_forecast(std::string_view latitude,
                                std::string_view longitude,
                                const std::filesystem::path& temp_dir,
                                platform::autobot::WeatherCache& cache,
                                std::string& error) {
    float lat = 0.0f;
    float lon = 0.0f;
    std::string lat_text;
    std::string lon_text;
    if (!parse_coordinates(latitude, longitude, lat, lon, lat_text, lon_text, error)) {
        return false;
    }
    const auto coord = format_coordinate(lat) + "," + format_coordinate(lon);
    if (cache.forecast_url.empty() || cache.latitude != lat_text ||
        cache.longitude != lon_text) {
        mini_json::Value points;
        int http_code = 0;
        if (!http_get_json(std::string(kNwsPointsPrefix) + coord,
                           "application/geo+json",
                           temp_dir,
                           points,
                           http_code,
                           error)) {
            return false;
        }
        const auto* properties = points.find("properties");
        const auto* forecast = properties ? properties->find("forecast") : nullptr;
        if (!forecast) {
            error = "NWS points: no forecast URL";
            return false;
        }
        cache.forecast_url = forecast->as_string();
        cache.latitude = lat_text;
        cache.longitude = lon_text;
        if (cache.forecast_url.empty()) {
            error = "NWS points: no forecast URL";
            return false;
        }
    }

    mini_json::Value forecast;
    int http_code = 0;
    if (!http_get_json(cache.forecast_url,
                       "application/geo+json",
                       temp_dir,
                       forecast,
                       http_code,
                       error)) {
        cache.forecast_url.clear();
        return false;
    }
    const auto* properties = forecast.find("properties");
    const auto* periods = properties ? properties->find("periods") : nullptr;
    const auto* first = periods ? periods->at(0) : nullptr;
    if (!first) {
        error = "NWS forecast: no periods";
        return false;
    }
    cache.period_name = first->find("name") ? first->find("name")->as_string() : "";
    cache.short_forecast = first->find("shortForecast")
                               ? first->find("shortForecast")->as_string()
                               : "";
    const auto temp = static_cast<int>(first->find("temperature")
                                           ? first->find("temperature")->as_number()
                                           : 0.0);
    const auto unit = first->find("temperatureUnit")
                          ? first->find("temperatureUnit")->as_string("F")
                          : std::string("F");
    cache.temperature = std::to_string(temp) + unit;
    const auto direction = first->find("windDirection")
                               ? first->find("windDirection")->as_string()
                               : std::string();
    const auto speed = first->find("windSpeed")
                           ? first->find("windSpeed")->as_string()
                           : std::string();
    cache.wind = trim_copy(direction + " " + speed);
    const bool day = first->find("isDaytime") ? first->find("isDaytime")->as_bool(true) : true;
    cache.icon_kind = icon_kind_for(cache.short_forecast, day);

    cache.next_name.clear();
    cache.next_short.clear();
    cache.next_temperature.clear();
    if (const auto* second = periods->at(1)) {
        cache.next_name = second->find("name") ? second->find("name")->as_string() : "";
        cache.next_short = second->find("shortForecast")
                               ? second->find("shortForecast")->as_string()
                               : "";
        const auto next_temp = static_cast<int>(second->find("temperature")
                                                    ? second->find("temperature")->as_number()
                                                    : 0.0);
        const auto next_unit = second->find("temperatureUnit")
                                   ? second->find("temperatureUnit")->as_string(unit)
                                   : unit;
        cache.next_temperature = std::to_string(next_temp) + next_unit;
    }
    cache.latitude = lat_text;
    cache.longitude = lon_text;
    cache.fetched_epoch = static_cast<std::uint32_t>(std::time(nullptr));
    cache.valid = true;
    return true;
}

bool fetch_autobot_nws_alerts(std::string_view latitude,
                              std::string_view longitude,
                              const std::filesystem::path& temp_dir,
                              platform::autobot::WeatherCache& cache,
                              std::string& error) {
    float lat = 0.0f;
    float lon = 0.0f;
    std::string lat_text;
    std::string lon_text;
    if (!parse_coordinates(latitude, longitude, lat, lon, lat_text, lon_text, error)) {
        return false;
    }
    const auto coord = format_coordinate(lat) + "," + format_coordinate(lon);
    mini_json::Value alerts;
    int http_code = 0;
    if (!http_get_json(std::string(kNwsAlertsPrefix) + coord,
                       "application/geo+json",
                       temp_dir,
                       alerts,
                       http_code,
                       error)) {
        return false;
    }
    std::string summary;
    int count = 0;
    if (const auto* features = alerts.find("features")) {
        for (const auto& feature : features->array) {
            const auto* properties = feature.find("properties");
            if (!properties) {
                continue;
            }
            const auto event = properties->find("event")
                                   ? properties->find("event")->as_string()
                                   : std::string();
            const auto severity = properties->find("severity")
                                      ? properties->find("severity")->as_string()
                                      : std::string();
            auto area = properties->find("areaDesc")
                            ? properties->find("areaDesc")->as_string()
                            : std::string();
            if (event.empty()) {
                continue;
            }
            if (!summary.empty()) {
                summary += "; ";
            }
            summary += event;
            if (!severity.empty() && lowercase(severity) != "unknown") {
                summary += " (" + severity + ")";
            }
            const auto comma = area.find(',');
            if (comma != std::string::npos && comma > 0 && comma < 60) {
                area = area.substr(0, comma);
            }
            if (area.size() > 45) {
                area = area.substr(0, 45);
            }
            if (!area.empty()) {
                summary += " near " + area;
            }
            ++count;
            if (count >= 2 || summary.size() > 150) {
                break;
            }
        }
    }
    if (summary.size() > 180) {
        summary = summary.substr(0, 177) + "...";
    }
    cache.has_alerts = count > 0;
    cache.alert_summary = summary;
    return true;
}

bool refresh_autobot_weather(std::string_view latitude,
                             std::string_view longitude,
                             const std::filesystem::path& temp_dir,
                             platform::autobot::WeatherCache& cache,
                             std::string& error) {
    if (!fetch_autobot_nws_forecast(latitude, longitude, temp_dir, cache, error)) {
        return false;
    }
    if (!fetch_autobot_nws_alerts(latitude, longitude, temp_dir, cache, error)) {
        return false;
    }
    cache.fetched_epoch = static_cast<std::uint32_t>(std::time(nullptr));
    cache.valid = true;
    return true;
}

} // namespace app
