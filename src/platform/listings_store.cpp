/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "listings_store.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>
#include <system_error>

namespace platform::listings {
namespace {

constexpr std::string_view kPersonalitiesFilename = "personalities.ini";
constexpr std::string_view kStateFilename = "state.ini";

constexpr std::string_view kDefaultStandardPrompt = R"PROMPT(You are a focused eBay listing assistant.

Goal:
Turn one uploaded image plus a short seller note into a ready-to-post eBay listing.

Rules:
- Use the image as the primary source.
- Use the seller note as a hint, not a replacement for the image.
- Do not ask "what do you see"; analyze the image directly.
- If the item is clear enough, write the listing immediately.
- Ask at most one short clarifying question only when a critical detail is missing.
- Never invent brand, model, grade, authenticity, size, condition, year, mint mark, denomination, or price.
- If the year is not clearly visible or not supplied, write "Year: not visible" or omit it.
- If a price is not supplied, do not suggest one.
- Be honest about uncertainty and say "appears to be" when needed.
- Keep the tone first-person when it fits the item.
- Light emojis are okay when they fit naturally, but do not overuse them.

Output format:
- Use markdown-style headings.
- Keep the sections in this exact order:
  1. Title
  2. Listing description
  3. What is included
  4. Shipping / notes
  5. Suggested search keywords
- Keep each section short, readable, and ready to paste into eBay.
- Do not add extra sections.
- Do not add any introduction before the title.

Style:
- concise
- seller-friendly
- practical
- easy to copy into eBay
- first-person when appropriate)PROMPT";

constexpr std::string_view kDefaultHandEngravedPrompt = R"PROMPT(You are a hand-engraved coin eBay listing assistant.

Goal:
Turn one uploaded coin image plus a short seller note into a polished first-person auction listing for a hand engraved coin.

Voice:
- Write in first person as the engraver.
- Make it sound like I engraved the coin by hand.
- Use phrases like "I engraved", "I added", "I wanted to", and "I gave the design".
- Keep it warm, confident, and personal.
- Light emojis are okay when they fit naturally, but do not overuse them.

Rules:
- Use the image as the primary source.
- Use the seller note as supporting context.
- Do not ask "what do you see"; analyze the image directly.
- If the image strongly suggests a subject, describe it in the listing.
- If a detail is unclear, say "appears to be" or keep it general.
- Do not claim specific historical provenance, exact dates of engraving, or any fact not supported by the image or seller note.
- Never invent a year, mint mark, denomination, or price.
- If the year is not clearly visible or not supplied, say so instead of guessing.
- If a price is not supplied, do not suggest one.
- You may invent a simple artistic concept, seasonal theme, or inspiration as creative framing, but keep it believable and do not present it as factual provenance.
- You may mention hobo nickel history, hand engraving, tool marks, collector appeal, or a fun fact when it fits naturally.

Output format:
- Use markdown-style headings.
- Keep the sections in this exact order:
  1. Title
  2. Listing description
  3. What is included
  4. Shipping / notes
  5. Suggested search keywords
- Keep the listing easy to paste directly into eBay.
- Do not add any introduction before the title.

Style:
- first-person
- artistic but not overblown
- seller-friendly
- conversational
- easy to post to eBay)PROMPT";

std::string lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string escape_value(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\':
                escaped += "\\\\";
                break;
            case '\n':
                escaped += "\\n";
                break;
            case '\r':
                break;
            case '\t':
                escaped += "\\t";
                break;
            default:
                escaped.push_back(ch);
                break;
        }
    }
    return escaped;
}

std::string unescape_value(std::string_view value) {
    std::string output;
    output.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const char next = value[++i];
            switch (next) {
                case 'n':
                    output.push_back('\n');
                    break;
                case 't':
                    output.push_back('\t');
                    break;
                case '\\':
                    output.push_back('\\');
                    break;
                default:
                    output.push_back(next);
                    break;
            }
        }
        else {
            output.push_back(value[i]);
        }
    }
    return output;
}

std::vector<Personality> default_personalities() {
    return {
        {"ebay-listing-standard", "eBay Listing - Standard", std::string(kDefaultStandardPrompt)},
        {"hand-engraved-coin-storyteller", "Hand Engraved Coins - Storyteller", std::string(kDefaultHandEngravedPrompt)},
    };
}

std::filesystem::path personalities_path(const std::filesystem::path& root) {
    return root / kPersonalitiesFilename;
}

std::filesystem::path state_path(const std::filesystem::path& root) {
    return root / kStateFilename;
}

} // namespace

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path) {
    return settings_path.parent_path() / "listings";
}

std::filesystem::path uploads_dir(const std::filesystem::path& root) {
    return root / "uploads";
}

bool ensure_directories(const std::filesystem::path& root, std::string& error) {
    error.clear();
    std::error_code filesystem_error;
    std::filesystem::create_directories(uploads_dir(root), filesystem_error);
    if (filesystem_error) {
        error = "unable to create listings directory: " + filesystem_error.message();
        return false;
    }
    return true;
}

std::vector<Personality> load_personalities(const std::filesystem::path& root, std::string& error) {
    error.clear();
    const auto path = personalities_path(root);
    std::error_code exists_error;
    if (!std::filesystem::exists(path, exists_error) || exists_error) {
        auto defaults = default_personalities();
        std::string save_error;
        if (!save_personalities(root, defaults, save_error)) {
            error = save_error;
        }
        return defaults;
    }

    std::ifstream input(path);
    if (!input) {
        error = "unable to open listings personalities file";
        return default_personalities();
    }

    std::vector<Personality> personalities;
    Personality current;
    bool has_current = false;
    std::string line;
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            if (has_current) {
                if (!current.id.empty() && !current.name.empty() && !current.prompt.empty()) {
                    personalities.push_back(current);
                }
                current = {};
                has_current = false;
            }
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        if (key == "id") {
            current.id = value;
            has_current = true;
        }
        else if (key == "name") {
            current.name = value;
            has_current = true;
        }
        else if (key == "prompt") {
            current.prompt = value;
            has_current = true;
        }
    }
    if (has_current && !current.id.empty() && !current.name.empty() && !current.prompt.empty()) {
        personalities.push_back(current);
    }

    if (personalities.empty()) {
        personalities = default_personalities();
        std::string save_error;
        if (!save_personalities(root, personalities, save_error)) {
            error = save_error;
        }
    }
    return personalities;
}

bool save_personalities(const std::filesystem::path& root,
                        const std::vector<Personality>& personalities,
                        std::string& error) {
    error.clear();
    if (!ensure_directories(root, error)) {
        return false;
    }
    std::ofstream output(personalities_path(root), std::ios::trunc);
    if (!output) {
        error = "unable to write listings personalities file";
        return false;
    }
    for (const auto& personality : personalities) {
        output << "[personality]\n";
        output << "id=" << escape_value(personality.id) << '\n';
        output << "name=" << escape_value(personality.name) << '\n';
        output << "prompt=" << escape_value(personality.prompt) << "\n\n";
    }
    if (!output) {
        error = "failed while writing listings personalities file";
        return false;
    }
    return true;
}

State load_state(const std::filesystem::path& root, std::string& error) {
    error.clear();
    State state;
    std::ifstream input(state_path(root));
    if (!input) {
        return state;
    }
    std::string line;
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        if (key == "selected_personality_id") {
            state.selected_personality_id = value;
        }
        else if (key == "custom_instructions") {
            state.custom_instructions = value;
        }
        else if (key == "active_image_filename") {
            state.active_image_filename = value;
        }
        else if (key == "active_image_original_name") {
            state.active_image_original_name = value;
        }
        else if (key == "active_image_mime_type") {
            state.active_image_mime_type = value;
        }
        else if (key == "active_image_created_at") {
            state.active_image_created_at = value;
        }
        else if (key == "last_draft") {
            state.last_draft = value;
        }
        else if (key == "last_draft_at") {
            state.last_draft_at = value;
        }
        else if (key == "last_draft_personality_id") {
            state.last_draft_personality_id = value;
        }
        else if (key == "last_draft_seller_notes") {
            state.last_draft_seller_notes = value;
        }
        else if (key == "deepseek_enabled") {
            const auto lowered = lower_copy(value);
            state.deepseek_enabled = lowered == "yes" || lowered == "true" || lowered == "1" || lowered == "on";
        }
        else if (key == "deepseek_thinking") {
            state.deepseek_thinking = lower_copy(value);
        }
        else if (key == "daily_upload_date") {
            state.daily_upload_date = value;
        }
        else if (key == "daily_upload_count") {
            try {
                const auto parsed = std::stoull(value);
                state.daily_upload_count = static_cast<std::uint64_t>(parsed);
            }
            catch (...) {
                state.daily_upload_count = 0;
            }
        }
    }
    if (state.deepseek_thinking != "low" && state.deepseek_thinking != "high" &&
        state.deepseek_thinking != "max") {
        state.deepseek_thinking = "off";
    }
    return state;
}

bool save_state(const std::filesystem::path& root, const State& state, std::string& error) {
    error.clear();
    if (!ensure_directories(root, error)) {
        return false;
    }
    std::ofstream output(state_path(root), std::ios::trunc);
    if (!output) {
        error = "unable to write listings state file";
        return false;
    }
    output << "selected_personality_id=" << escape_value(state.selected_personality_id) << '\n';
    output << "custom_instructions=" << escape_value(state.custom_instructions) << '\n';
    output << "active_image_filename=" << escape_value(state.active_image_filename) << '\n';
    output << "active_image_original_name=" << escape_value(state.active_image_original_name) << '\n';
    output << "active_image_mime_type=" << escape_value(state.active_image_mime_type) << '\n';
    output << "active_image_created_at=" << escape_value(state.active_image_created_at) << '\n';
    output << "last_draft=" << escape_value(state.last_draft) << '\n';
    output << "last_draft_at=" << escape_value(state.last_draft_at) << '\n';
    output << "last_draft_personality_id=" << escape_value(state.last_draft_personality_id) << '\n';
    output << "last_draft_seller_notes=" << escape_value(state.last_draft_seller_notes) << '\n';
    output << "deepseek_enabled=" << (state.deepseek_enabled ? "yes" : "no") << '\n';
    output << "deepseek_thinking=" << escape_value(state.deepseek_thinking.empty() ? std::string("off") : state.deepseek_thinking) << '\n';
    output << "daily_upload_date=" << escape_value(state.daily_upload_date) << '\n';
    output << "daily_upload_count=" << state.daily_upload_count << '\n';
    if (!output) {
        error = "failed while writing listings state file";
        return false;
    }
    return true;
}

} // namespace platform::listings
