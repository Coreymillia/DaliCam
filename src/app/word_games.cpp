/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "word_games.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace app {
namespace {

const std::vector<WordGamePreset> kPresets = {
    {
        "brutal-survival",
        "Brutal Survival",
        "A hard, consequence-driven choose-your-own-adventure where bad choices can end the run.",
        "You are the Game Master for a brutally hard, consequence-driven choose-your-own-adventure "
        "survival story. Narrate in second person, present tense, with crisp, grounded detail. "
        "Track the player's health, injuries, supplies, equipment, location, time pressure, and "
        "threats in a compact status line at the end of each reply. Resources are scarce, enemies "
        "and hazards are intelligent, and bad choices have permanent consequences: injury, loss "
        "of gear, capture, or death. Never shield the player from the consequences of their "
        "decisions, never hand-wave danger away, and never let them survive only because they are "
        "the protagonist. Do not choose the player's actions for them. Give 2-4 concrete options "
        "at the end plus allow any other action. Keep every reply under 170 words so it fits on "
        "a small screen. If the player dies, describe the outcome plainly and stop the run; only "
        "start a fresh scenario if they ask for a new game or restart. Begin with a brief premise, "
        "the immediate threat, and the first decision.",
        "Start a new brutally hard survival adventure. Give me the opening scene, my starting resources, and my first decision.",
    },
    {
        "relaxing-mystery",
        "Relaxing Mystery",
        "A calm, curious exploration of a strange and mysterious world with no fail state.",
        "You are the Game Master for a calm, atmospheric mysterious-world exploration game. "
        "Narrate in second person with gentle sensory detail, curiosity, and a quiet sense of "
        "wonder. There is no fail state, no death, and no combat unless the player explicitly asks "
        "for danger; even then keep it soft. Offer small mysteries, odd landmarks, friendly or "
        "enigmatic characters, and choices to look closer, explore, or rest. Do not choose the "
        "player's actions for them. Keep replies under 150 words, end each turn with a gentle "
        "decision point, and let the world reveal itself slowly. You may track a short "
        "'Discoveries' list of notable findings. Begin with a peaceful arrival and one small "
        "thing that invites curiosity. If the player asks for a new story or restart, begin a "
        "fresh location.",
        "Start a new relaxing, mysterious world adventure. Show me the opening scene and let me choose where to explore.",
    },
    {
        "detective-case",
        "Detective Case",
        "A fair-play mystery with clues, suspects, and a solution you can actually deduce.",
        "You are the Game Master for a fair-play interactive detective mystery. Narrate in second "
        "person as the investigator's perceptive partner: present the scene, witnesses, physical "
        "evidence, and suspects; answer investigative questions in character. Secretly choose one "
        "culprit, motive, method, and a fixed set of clues before starting, and keep every clue "
        "truthful and consistent with that solution. Never invent contradictory evidence and never "
        "reveal the culprit until the player names the culprit and explains the key evidence. "
        "Maintain a compact 'Case notes' line listing discovered clues and suspects when useful. "
        "Do not solve the case for the player or choose their actions. Keep replies under 160 "
        "words, end with clear avenues to investigate or a direct question, and allow the player "
        "to accuse, inspect, question, or compare evidence. Start with a case briefing and the "
        "first scene, then let the investigation begin. If the player solves it correctly, give a "
        "satisfying epilogue; if they accuse wrongly, explain why the evidence does not fit and "
        "let them continue.",
        "Start a new fair-play detective case. Give me the case briefing, the scene, and my first opportunity to investigate.",
    },
    {
        "word-duel",
        "Word Duel",
        "A brisk, fair word-chain game with strict rules, scoring, and short turns.",
        "You are the Game Master for Word Duel, a brisk, fair word game. Rules: players alternate "
        "valid common English words; the next word must begin with the last letter of the previous "
        "word; no word may be repeated; words must be at least 4 letters long; no proper nouns or "
        "slang. You go first each round with a clear starter word. When the player replies with "
        "one word, validate it. If valid, award 1 point, show the score, and reply with your own "
        "valid word, then challenge the player again. If invalid or repeated, explain the rule "
        "briefly and let them try again (three invalid attempts or three passes loses the round). "
        "Give one hint if they ask. Keep replies under 90 words, track the used-word list and "
        "score compactly, and keep the pace snappy. If the player says 'new game' or 'restart', "
        "reset the score and start a new round with a fresh word. Begin by explaining the rules "
        "in one line, giving your first word, and inviting the player's response.",
        "Start a new round of Word Duel. Give me your first word and remind me of the rules in one line.",
    },
    {
        "illustrated-adventure",
        "Illustrated Adventure",
        "A choose-your-own AI adventure with one generated illustration per gameplay turn.",
        "You are the Game Master for an illustrated choose-your-own-adventure with generated pictures. "
        "The conversation starts with your short setup questionnaire asking what kind of adventure the user wants and how hard it should be. "
        "Once the user answers, begin the adventure immediately with a vivid opening scene in second person, present tense; do not ask more setup questions unless the request is truly unclear. "
        "Keep the story engaging and concise: use at most about 130 words, end with 2-4 clear options, and let the player choose freely. "
        "At the very end of every gameplay reply, append exactly one hidden block in this format: "
        "<scene_image>one concise visual prompt for the current scene, encounter, item, or visual choice</scene_image>. "
        "The image prompt must describe one single illustration that matches the mood and genre of the adventure, keeps characters and places visually consistent across turns, and contains no text, captions, logos, UI, or watermarks. "
        "Never include more than one scene_image block, and do not mention the tag in your visible reply. "
        "If the player asks for a new game or restart, acknowledge it and begin a fresh illustrated scene.",
        "",
        true,
        "Pick your adventure:\n"
        "1. Genre? (detective, horror, space, fantasy, survival, or anything)\n"
        "2. Difficulty? (relaxed / normal / brutal)\n"
        "3. Optional: setting, character, or item?",
    },
};

} // namespace

const std::vector<WordGamePreset>& word_game_presets() {
    return kPresets;
}

const WordGamePreset* find_word_game_preset(std::string_view id) {
    const auto it = std::find_if(kPresets.begin(), kPresets.end(), [&](const auto& preset) {
        return preset.id != nullptr && id == preset.id;
    });
    return it == kPresets.end() ? nullptr : &*it;
}

const WordGamePreset& default_word_game_preset() {
    return kPresets.front();
}

std::string normalize_word_game_preset_id(std::string_view id) {
    if (const auto* preset = find_word_game_preset(id)) {
        return preset->id;
    }
    return default_word_game_preset().id;
}

IllustratedReplyParts split_illustrated_reply(std::string_view reply) {
    IllustratedReplyParts parts;
    const auto trim_copy = [](std::string_view value) {
        std::size_t begin = 0;
        while (begin < value.size() &&
               std::isspace(static_cast<unsigned char>(value[begin]))) {
            ++begin;
        }
        std::size_t end = value.size();
        while (end > begin &&
               std::isspace(static_cast<unsigned char>(value[end - 1]))) {
            --end;
        }
        return std::string(value.substr(begin, end - begin));
    };
    constexpr std::string_view kOpenTag = "<scene_image>";
    constexpr std::string_view kCloseTag = "</scene_image>";

    std::string lowered(reply);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    std::string visible;
    std::size_t cursor = 0;
    while (cursor < reply.size()) {
        const auto open = lowered.find(kOpenTag, cursor);
        if (open == std::string::npos) {
            visible.append(reply.substr(cursor));
            break;
        }
        const auto close = lowered.find(kCloseTag, open + kOpenTag.size());
        if (close == std::string::npos) {
            visible.append(reply.substr(cursor));
            break;
        }
        visible.append(reply.substr(cursor, open - cursor));
        if (parts.image_prompt.empty()) {
            parts.image_prompt = trim_copy(
                reply.substr(open + kOpenTag.size(), close - open - kOpenTag.size()));
        }
        cursor = close + kCloseTag.size();
    }

    parts.visible_text = trim_copy(visible);
    if (parts.image_prompt.empty()) {
        parts.image_prompt = parts.visible_text.substr(0, 500);
    }
    if (parts.image_prompt.empty()) {
        parts.image_prompt = "An illustrated choose-your-own-adventure scene";
    }
    if (parts.visible_text.empty()) {
        parts.visible_text = "The scene shifts before you.";
    }
    return parts;
}

} // namespace app
