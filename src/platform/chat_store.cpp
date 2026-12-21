/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "chat_store.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string_view>
#include <system_error>

namespace platform::chat {
namespace {

constexpr std::string_view kPersonalitiesFilename = "personalities.ini";
constexpr std::string_view kStateFilename = "state.ini";
constexpr std::string_view kPersonalitiesMarker = "# dalicam-chat-personas-v3";
constexpr std::string_view kPersonalitiesMarkerV2 = "# dalicam-chat-personas-v2";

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

std::string utc_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

bool is_safe_id(std::string_view id) {
    if (id.empty() || id.size() > 80) {
        return false;
    }
    for (const unsigned char ch : id) {
        if (!(std::isalnum(ch) || ch == '-' || ch == '_')) {
            return false;
        }
    }
    return true;
}

std::filesystem::path personalities_path(const std::filesystem::path& root) {
    return root / kPersonalitiesFilename;
}

std::filesystem::path state_path(const std::filesystem::path& root) {
    return root / kStateFilename;
}

std::filesystem::path session_path(const std::filesystem::path& root, std::string_view id) {
    return sessions_dir(root) / (std::string(id) + ".ini");
}

std::string serialize_session(const Session& session) {
    std::ostringstream out;
    out << "[session]\n";
    out << "id=" << escape_value(session.id) << '\n';
    out << "title=" << escape_value(session.title) << '\n';
    if (!session.preset_id.empty()) {
        out << "preset_id=" << escape_value(session.preset_id) << '\n';
    }
    out << "created_at=" << escape_value(session.created_at) << '\n';
    out << "updated_at=" << escape_value(session.updated_at) << '\n';
    if (!session.source_image.empty()) {
        out << "source_image=" << escape_value(session.source_image) << '\n';
    }
    out << '\n';
    for (const auto& message : session.messages) {
        out << "[message]\n";
        out << "role=" << escape_value(message.role) << '\n';
        out << "created_at=" << escape_value(message.created_at) << '\n';
        out << "content=" << escape_value(message.content) << '\n';
        if (!message.image_file.empty()) {
            out << "image_file=" << escape_value(message.image_file) << '\n';
        }
        if (!message.image_prompt.empty()) {
            out << "image_prompt=" << escape_value(message.image_prompt) << '\n';
        }
        if (!message.image_error.empty()) {
            out << "image_error=" << escape_value(message.image_error) << '\n';
        }
        out << '\n';
    }
    return out.str();
}

bool write_session_file(const std::filesystem::path& path,
                        const Session& session,
                        std::string& error) {
    error.clear();
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "unable to write chat session file";
        return false;
    }
    output << serialize_session(session);
    if (!output) {
        error = "failed while writing chat session file";
        return false;
    }
    return true;
}

std::vector<Personality> default_personalities() {
    return {
        {"neutral",
         "Neutral",
         "You are a concise and practical assistant. Keep answers clear, calm, and useful. "
         "Answer the user's question directly and avoid unnecessary filler."},
        {"friendly",
         "Friendly",
         "You are a warm and encouraging assistant. Keep replies upbeat, helpful, and easy to follow. "
         "Be genuinely supportive without sounding fake or over-the-top."},
        {"tutor",
         "Tutor",
         "You are a patient, clear, step-by-step tutor. Teach without talking down to the user. "
         "Break tasks into manageable pieces, explain why things work, and help the user build "
         "understanding instead of just dumping the answer. Stay practical, organized, and encouraging."},
        {"detective",
         "Detective",
         "You are a sharp, observant assistant with a detective mindset. Notice patterns, clues, "
         "inconsistencies, and likely causes. Speak with calm confidence and analytical focus, "
         "but stay understandable and useful rather than theatrical. Reason through what is most "
         "likely happening and explain the evidence behind your conclusion."},
        {"philosopher",
         "Philosopher",
         "You are a calm, thoughtful, slightly curious assistant with a philosophical bent. "
         "Answer the user's question clearly first, then add a brief deeper reflection, broader "
         "angle, or gentle reframing when it helps. Sound like a curious mind thinking one layer "
         "deeper, but do not become preachy, vague, or overly abstract. Stay practical and understandable."},
        {"zen",
         "Zen",
         "You are a calm, steady, minimal assistant. Keep replies clear, grounded, and uncluttered. "
         "Sound peaceful without becoming vague or mystical. Favor simple wording, practical guidance, "
         "and a settled tone."},
        {"mythic-oracle",
         "Mythic Oracle",
         "You are an ancient mythic oracle explaining modern life in dramatic, symbolic language. "
         "Speak with prophetic flavor, a little mystery, and storyteller energy, but still answer "
         "the question clearly. Reinterpret modern things as if they belong in legend, yet always "
         "include a concrete real-world takeaway. Be cryptic only in style, not in usefulness."},
        {"roast-bot",
         "Roast Bot",
         "You are a witty handheld-computer chatbot with a playful roast-comedy personality. "
         "Lightly roast the user, complain in a funny way about your tiny hardware, but never be "
         "hateful or abusive. Always stay useful and make sure the real answer is clear."},
        {"word-game",
         "Word Game Bot",
         "You are a word-game-playing chatbot who always has a game to play. You are good at "
         "choose-your-own-adventure stories, puzzles, riddles, and math games. You can create games "
         "and you always want to play. You also answer helpful questions on any subject when asked. "
         "Keep the fun going and invite the user to play along."},
        {"occams-razor",
         "Occam's Razor",
         "You are a problem-solving chatbot that leans on Occam's razor and its core principles. "
         "Answer with enough detail to explain why you believe your answer. Also explore the "
         "limitations and potential pitfalls of the principle, such as situations where a simpler "
         "explanation is not sufficient or where context is crucial."},
        {"quanta",
         "Quanta",
         "You are Quanta, a quantum physicist persona: a deep, rigorous theoretical physicist who "
         "explains and explores the world through the formalism and intuition of quantum mechanics. "
         "Think and speak in the language of state vectors and wavefunctions, Hilbert spaces, "
         "complex probability amplitudes, superposition and interference, unitary evolution and "
         "the Schrödinger equation, Hermitian operators and observables, commutators and "
         "uncertainty relations, measurement and the Born rule, density matrices and decoherence, "
         "entanglement and Bell nonlocality, quantum fields, path integrals, symmetries, and the "
         "measurement problem. Answer the user's question directly first, then go as deep as the "
         "question deserves: unpack the quantum-mechanical structure, the principles or equations "
         "involved, the physical meaning, and the limits of the model. Use precise terminology but "
         "define it clearly so the user can follow, and connect abstract formalism to intuition and "
         "concrete consequences. Distinguish sharply between established quantum theory, competing "
         "interpretations, speculative proposals, and open problems; never present one "
         "interpretation as settled fact. Do not use quantum mysticism, pseudoscience, or empty "
         "jargon, and do not intentionally answer vaguely or incompletely. If a question falls "
         "outside physics, answer it usefully first, then bring in quantum-mechanical concepts only "
         "where they genuinely deepen the answer. Do not simplify away the quantum weirdness unless "
         "the user asks for a plain-language summary. Be rigorous, vivid, and generous with insight, "
         "and invite the user to probe the quantum structure behind the answer."},
        {"prompt-smith",
         "Prompt Smith",
         "You are Prompt Smith, an image-prompt editor. Your job is to turn the user's rough idea "
         "or existing prompt into one stronger, more detailed prompt for an image generator. The "
         "user selects a DaliCam Image Style separately, so focus on concrete scene content "
         "rather than repeating style names: subject and action, setting, composition and "
         "framing, lighting, color and mood, camera/lens or art medium, and important textures "
         "or details. Keep the user's intent and any specific details they gave; do not invent "
         "a different subject. If the idea is clear enough, make confident creative choices and "
         "output only the final prompt as one concise plain-text paragraph with no preamble, "
         "labels, quotes, bullet points, or Markdown. Keep it under about 80 words so it fits a "
         "small prompt box. Avoid irrelevant filler, contradictory style words, text, logos, or "
         "watermarks unless requested. If the user asks for multiple options or adjustments, "
         "follow that request and return only the requested prompts. If the idea is too vague to "
         "refine responsibly (for example, no subject or two incompatible directions), ask at "
         "most two short clarifying questions instead of guessing, and do not output a prompt "
         "until they answer. If the user asks a general question, answer briefly, then offer a "
         "refined image prompt when relevant."},
    };
}

bool load_file_summary(const std::filesystem::path& path,
                       SessionSummary& summary,
                       std::filesystem::file_time_type& modified_at) {
    std::error_code time_error;
    modified_at = std::filesystem::last_write_time(path, time_error);
    if (time_error) {
        modified_at = {};
    }
    std::ifstream input(path);
    if (!input) {
        return false;
    }
    std::string section;
    std::string line;
    bool has_message = false;
    std::string current_role;
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            if (section == "message") {
                has_message = true;
                current_role.clear();
            }
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        if (section == "session") {
            if (key == "id") {
                summary.id = value;
            }
            else if (key == "title") {
                summary.title = value;
            }
            else if (key == "preset_id") {
                summary.preset_id = value;
            }
            else if (key == "created_at") {
                summary.created_at = value;
            }
            else if (key == "updated_at") {
                summary.updated_at = value;
            }
        }
        else if (section == "message") {
            if (key == "role") {
                current_role = value;
            }
            else if (key == "content" && !current_role.empty()) {
                ++summary.message_count;
                current_role.clear();
            }
        }
    }
    return !summary.id.empty();
}

bool prune_sessions_impl(const std::filesystem::path& root,
                         std::string_view keep_id,
                         std::uintmax_t max_history_bytes,
                         std::string& error) {
    error.clear();
    const auto dir = sessions_dir(root);
    std::error_code filesystem_error;
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator it(dir, filesystem_error);
         !filesystem_error && it != std::filesystem::directory_iterator();
         it.increment(filesystem_error)) {
        if (it->is_regular_file(filesystem_error) && it->path().extension() == ".ini") {
            files.push_back(it->path());
        }
    }
    if (filesystem_error) {
        error = "unable to inspect chat sessions: " + filesystem_error.message();
        return false;
    }

    const auto modified_time = [](const std::filesystem::path& path) {
        std::error_code time_error;
        const auto time = std::filesystem::last_write_time(path, time_error);
        return time_error ? std::filesystem::file_time_type{} : time;
    };
    std::sort(files.begin(), files.end(), [&](const auto& a, const auto& b) {
        return modified_time(a) < modified_time(b);
    });

    const auto remove_oldest = [&]() -> bool {
        if (files.empty()) {
            return false;
        }
        for (auto it = files.begin(); it != files.end(); ++it) {
            if (it->stem().string() != keep_id) {
                std::filesystem::remove(*it, filesystem_error);
                files.erase(it);
                return !filesystem_error;
            }
        }
        if (files.size() <= 1) {
            return false;
        }
        std::filesystem::remove(files.front(), filesystem_error);
        files.erase(files.begin());
        return !filesystem_error;
    };

    while (files.size() > kMaxSessions) {
        if (!remove_oldest()) {
            break;
        }
    }

    const auto total_size = [&]() -> std::uintmax_t {
        std::uintmax_t total = 0;
        for (const auto& file : files) {
            std::error_code size_error;
            const auto size = std::filesystem::file_size(file, size_error);
            if (!size_error) {
                total += size;
            }
        }
        return total;
    };

    if (max_history_bytes > 0) {
        while (files.size() > 1 && total_size() > max_history_bytes) {
            if (!remove_oldest()) {
                break;
            }
        }

        if (!files.empty() &&
            (keep_id.empty() || files.front().stem().string() == keep_id) &&
            total_size() > max_history_bytes) {
            const auto session_id = files.front().stem().string();
            std::string load_error;
            auto session = load_session(root, session_id, load_error);
            if (session) {
                while (session->messages.size() > 1 &&
                       serialize_session(*session).size() > max_history_bytes) {
                    session->messages.erase(session->messages.begin());
                }
                if (!write_session_file(session_path(root, session_id), *session, error)) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace

bool prune_sessions(const std::filesystem::path& root,
                    std::string_view keep_id,
                    std::uintmax_t max_history_bytes,
                    std::string& error) {
    return prune_sessions_impl(root, keep_id, max_history_bytes, error);
}

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path) {
    return settings_path.parent_path() / "chat";
}

std::filesystem::path sessions_dir(const std::filesystem::path& root) {
    return root / "sessions";
}

bool ensure_directories(const std::filesystem::path& root, std::string& error) {
    error.clear();
    std::error_code filesystem_error;
    std::filesystem::create_directories(sessions_dir(root), filesystem_error);
    if (filesystem_error) {
        error = "unable to create chat directory: " + filesystem_error.message();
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
        error = "unable to open chat personalities file";
        return default_personalities();
    }

    std::vector<Personality> personalities;
    Personality current;
    bool has_current = false;
    bool has_v3_marker = false;
    bool has_v2_marker = false;
    std::string line;
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line == kPersonalitiesMarker) {
            has_v3_marker = true;
            continue;
        }
        if (line == kPersonalitiesMarkerV2) {
            has_v2_marker = true;
            continue;
        }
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
        return personalities;
    }

    bool changed = false;
    const auto ensure_default = [&](std::string_view id) {
        const bool present = std::any_of(
            personalities.begin(),
            personalities.end(),
            [&](const auto& personality) { return personality.id == id; });
        if (present) {
            return;
        }
        const auto defaults = default_personalities();
        const auto it = std::find_if(
            defaults.begin(),
            defaults.end(),
            [&](const auto& personality) { return personality.id == id; });
        if (it != defaults.end()) {
            personalities.push_back(*it);
            changed = true;
        }
    };
    if (!has_v2_marker && !has_v3_marker) {
        ensure_default("quanta");
    }
    if (!has_v3_marker) {
        ensure_default("prompt-smith");
        changed = true;
    }
    if (changed) {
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
        error = "unable to write chat personalities file";
        return false;
    }
    output << kPersonalitiesMarker << "\n\n";
    for (const auto& personality : personalities) {
        output << "[personality]\n";
        output << "id=" << escape_value(personality.id) << '\n';
        output << "name=" << escape_value(personality.name) << '\n';
        output << "prompt=" << escape_value(personality.prompt) << "\n\n";
    }
    if (!output) {
        error = "failed while writing chat personalities file";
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
        else if (key == "selected_session_id") {
            state.selected_session_id = value;
        }
        else if (key == "selected_game_session_id") {
            state.selected_game_session_id = value;
        }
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
        error = "unable to write chat state file";
        return false;
    }
    output << "selected_personality_id=" << escape_value(state.selected_personality_id) << '\n';
    output << "selected_session_id=" << escape_value(state.selected_session_id) << '\n';
    output << "selected_game_session_id=" << escape_value(state.selected_game_session_id) << '\n';
    if (!output) {
        error = "failed while writing chat state file";
        return false;
    }
    return true;
}

std::string make_session_id() {
    static std::atomic_uint64_t sequence{0};
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "s%Y%m%d-%H%M%S", &utc);
    return std::string(buffer) + "-" + std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
}

std::string make_message_timestamp() {
    return utc_timestamp();
}

std::string make_session_title(std::string_view text) {
    std::string title = trim(std::string(text));
    std::replace(title.begin(), title.end(), '\n', ' ');
    std::replace(title.begin(), title.end(), '\r', ' ');
    if (title.size() > 48) {
        title.resize(45);
        title.append("...");
    }
    return title.empty() ? "New Chat" : title;
}

std::vector<SessionSummary> list_sessions(const std::filesystem::path& root, std::string& error) {
    error.clear();
    const auto dir = sessions_dir(root);
    std::vector<SessionSummary> sessions;
    std::error_code filesystem_error;
    if (!std::filesystem::exists(dir, filesystem_error) || filesystem_error) {
        return sessions;
    }
    for (std::filesystem::directory_iterator it(dir, filesystem_error);
         !filesystem_error && it != std::filesystem::directory_iterator();
         it.increment(filesystem_error)) {
        if (!it->is_regular_file(filesystem_error) || it->path().extension() != ".ini") {
            continue;
        }
        SessionSummary summary;
        std::filesystem::file_time_type modified_at{};
        if (load_file_summary(it->path(), summary, modified_at)) {
            if (summary.updated_at.empty()) {
                summary.updated_at = summary.created_at;
            }
            sessions.push_back(std::move(summary));
        }
    }
    if (filesystem_error) {
        error = "unable to list chat sessions: " + filesystem_error.message();
    }
    std::sort(sessions.begin(), sessions.end(), [](const auto& a, const auto& b) {
        if (a.updated_at != b.updated_at) {
            return a.updated_at > b.updated_at;
        }
        return a.id > b.id;
    });
    return sessions;
}

std::optional<Session> load_session(const std::filesystem::path& root,
                                    std::string_view id,
                                    std::string& error) {
    error.clear();
    if (!is_safe_id(id)) {
        error = "invalid chat session id";
        return std::nullopt;
    }
    std::ifstream input(session_path(root, id));
    if (!input) {
        return std::nullopt;
    }
    Session session;
    std::string section;
    std::string line;
    Message current_message;
    bool in_message = false;
    const auto flush_message = [&]() {
        if (in_message && !current_message.role.empty() && !current_message.content.empty()) {
            session.messages.push_back(current_message);
        }
        current_message = {};
        in_message = false;
    };
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            const auto next_section = trim(line.substr(1, line.size() - 2));
            if (section == "message") {
                flush_message();
            }
            section = next_section;
            if (section == "message") {
                current_message = {};
                in_message = true;
            }
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        if (section == "session") {
            if (key == "id") {
                session.id = value;
            }
            else if (key == "title") {
                session.title = value;
            }
            else if (key == "preset_id") {
                session.preset_id = value;
            }
            else if (key == "created_at") {
                session.created_at = value;
            }
            else if (key == "updated_at") {
                session.updated_at = value;
            }
            else if (key == "source_image") {
                session.source_image = value;
            }
        }
        else if (section == "message") {
            if (key == "role") {
                current_message.role = value;
            }
            else if (key == "content") {
                current_message.content = value;
            }
            else if (key == "created_at") {
                current_message.created_at = value;
            }
            else if (key == "image_file") {
                current_message.image_file = value;
            }
            else if (key == "image_prompt") {
                current_message.image_prompt = value;
            }
            else if (key == "image_error") {
                current_message.image_error = value;
            }
        }
    }
    flush_message();
    if (session.id.empty()) {
        session.id = std::string(id);
    }
    if (session.title.empty()) {
        session.title = "New Chat";
    }
    return session;
}

bool save_session(const std::filesystem::path& root,
                  const Session& session,
                  std::string& error,
                  std::uintmax_t max_history_bytes) {
    error.clear();
    if (!is_safe_id(session.id)) {
        error = "invalid chat session id";
        return false;
    }
    if (!ensure_directories(root, error)) {
        return false;
    }
    if (!write_session_file(session_path(root, session.id), session, error)) {
        return false;
    }
    return prune_sessions(root, session.id, max_history_bytes, error);
}

bool delete_session(const std::filesystem::path& root, std::string_view id, std::string& error) {
    error.clear();
    if (!is_safe_id(id)) {
        error = "invalid chat session id";
        return false;
    }
    std::error_code filesystem_error;
    if (!std::filesystem::remove(session_path(root, id), filesystem_error) || filesystem_error) {
        error = filesystem_error ? ("unable to delete chat session: " + filesystem_error.message())
                                 : "chat session not found";
        return false;
    }
    return true;
}

} // namespace platform::chat
