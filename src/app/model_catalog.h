/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <string_view>

namespace app {

enum class GenerationProvider {
    Gemini,
    OpenAI,
    Meta,
};

enum class ChatProvider {
    Gemini,
    OpenAI,
    Meta,
    DeepSeek,
};

struct ModelOption {
    std::string_view id;
    std::string_view label;
};

struct VoiceOption {
    std::string_view id;
    std::string_view tone;
};

inline constexpr std::string_view kDefaultGeminiModel = "gemini-nano-banana-2.1";
inline constexpr std::string_view kDefaultOpenAIModel = "gpt-image-2.5-flare";
inline constexpr std::string_view kDefaultMetaModel = "muse-image-2.0";
inline constexpr std::string_view kMetaListingModel = "muse-spark-1.3";
inline constexpr std::string_view kDefaultGeminiChatModel = "gemini-3.5-flash-lite";
inline constexpr std::string_view kDefaultOpenAIChatModel = "gpt-6-luna";
inline constexpr std::string_view kDefaultMetaChatModel = "muse-spark-1.3";
inline constexpr std::string_view kDefaultDeepSeekChatModel = "deepseek-flash";
inline constexpr std::string_view kDefaultDeepSeekThinking = "off";
inline constexpr std::string_view kMetaVideoModel = "muse-video-2.0";
inline constexpr double kMetaVideoPricePerSecond = 0.08;
inline constexpr std::string_view kGeminiVideoModel = "gemini-omni-1.2-flash";
inline constexpr std::string_view kGeminiVideoModelLabel = "Gemini Omni 1.2 Flash";
inline constexpr std::string_view kGeminiVideoDefaultResolution = "720p";
inline constexpr double kGeminiVideoPricePerSecond = 0.07;
inline constexpr double kGeminiVideoPricePerSecond360p = 0.023;
inline constexpr double kGeminiVideoPricePerSecond1080p = 0.104;
inline constexpr double kGeminiVideoPricePerSecond4k = 0.209;
inline constexpr std::string_view kDefaultGenerationProvider = "gemini";

inline constexpr std::array<ModelOption, 3> kGeminiModelOptions = {{
    {"gemini-nano-banana-2.1", "Nano Banana 2.1"},
    {"gemini-3.1-flash-lite-image", "3.1 Flash Lite"},
    {"gemini-3-pro-image", "3 Pro Image"},
}};

inline constexpr std::array<ModelOption, 4> kOpenAIModelOptions = {{
    {"gpt-image-2.5-flare", "2.5 Flare"},
    {"gpt-image-2.5-sunburst", "2.5 Sunburst"},
    {"gpt-image-2.6-flare", "2.6 Flare"},
    {"gpt-image-2.6-sunburst", "2.6 Sunburst"},
}};

inline constexpr std::array<ModelOption, 2> kMetaModelOptions = {{
    {"muse-image-2.0", "Muse Image 2"},
    {"muse-image-1.0", "Muse Image 1"},
}};

inline constexpr std::array<ModelOption, 2> kGeminiChatModelOptions = {{
    {"gemini-3.5-flash-lite", "3.5 Flash Lite"},
    {"gemini-4-hydrogen", "4 Hydrogen"},
}};

inline constexpr std::array<ModelOption, 2> kOpenAIChatModelOptions = {{
    {"gpt-6-luna", "6 Luna"},
    {"gpt-5.6-luna", "5.6 Luna"},
}};

inline constexpr std::array<ModelOption, 2> kMetaChatModelOptions = {{
    {"muse-spark-1.3", "Muse Spark 1.3"},
    {"muse-ember-1.1", "Muse Ember 1.1"},
}};

inline constexpr std::array<ModelOption, 2> kDeepSeekChatModelOptions = {{
    {"deepseek-flash", "DeepSeek Flash (V4.1)"},
    {"deepseek-v4-pro", "DeepSeek V4 Pro"},
}};

inline constexpr std::array<ModelOption, 4> kChatProviderOptions = {{
    {"gemini", "Gemini"},
    {"openai", "OpenAI"},
    {"meta", "Meta"},
    {"deepseek", "DeepSeek"},
}};

inline constexpr std::array<VoiceOption, 30> kVoiceOptions = {{
    {"Zephyr", "Bright"},
    {"Puck", "Upbeat"},
    {"Charon", "Informative"},
    {"Kore", "Firm"},
    {"Fenrir", "Excitable"},
    {"Leda", "Youthful"},
    {"Orus", "Firm"},
    {"Aoede", "Breezy"},
    {"Callirrhoe", "Easy-going"},
    {"Autonoe", "Bright"},
    {"Enceladus", "Breathy"},
    {"Iapetus", "Clear"},
    {"Umbriel", "Easy-going"},
    {"Algieba", "Smooth"},
    {"Despina", "Smooth"},
    {"Erinome", "Clear"},
    {"Algenib", "Gravelly"},
    {"Rasalgethi", "Informative"},
    {"Laomedeia", "Upbeat"},
    {"Achernar", "Soft"},
    {"Alnilam", "Firm"},
    {"Schedar", "Even"},
    {"Gacrux", "Mature"},
    {"Pulcherrima", "Forward"},
    {"Achird", "Friendly"},
    {"Zubenelgenubi", "Casual"},
    {"Vindemiatrix", "Gentle"},
    {"Sadachbia", "Lively"},
    {"Sadaltager", "Knowledgeable"},
    {"Sulafat", "Warm"},
}};

inline constexpr std::string_view provider_to_string(GenerationProvider provider) {
    switch (provider) {
        case GenerationProvider::Gemini:
            return "gemini";
        case GenerationProvider::OpenAI:
            return "openai";
        case GenerationProvider::Meta:
            return "meta";
    }
    return kDefaultGenerationProvider;
}

inline constexpr GenerationProvider provider_from_string(std::string_view provider) {
    if (provider == "openai") {
        return GenerationProvider::OpenAI;
    }
    if (provider == "meta") {
        return GenerationProvider::Meta;
    }
    return GenerationProvider::Gemini;
}

inline constexpr std::string_view provider_label(GenerationProvider provider) {
    switch (provider) {
        case GenerationProvider::Gemini:
            return "Gemini";
        case GenerationProvider::OpenAI:
            return "OpenAI";
        case GenerationProvider::Meta:
            return "Meta";
    }
    return "Gemini";
}

inline constexpr std::string_view chat_provider_to_string(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::Gemini: return "gemini";
        case ChatProvider::OpenAI: return "openai";
        case ChatProvider::Meta: return "meta";
        case ChatProvider::DeepSeek: return "deepseek";
    }
    return "gemini";
}

inline constexpr ChatProvider chat_provider_from_string(std::string_view provider) {
    if (provider == "openai") {
        return ChatProvider::OpenAI;
    }
    if (provider == "meta") {
        return ChatProvider::Meta;
    }
    if (provider == "deepseek") {
        return ChatProvider::DeepSeek;
    }
    return ChatProvider::Gemini;
}

inline constexpr std::string_view chat_provider_label(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::Gemini: return "Gemini";
        case ChatProvider::OpenAI: return "OpenAI";
        case ChatProvider::Meta: return "Meta";
        case ChatProvider::DeepSeek: return "DeepSeek";
    }
    return "Gemini";
}

inline constexpr ChatProvider chat_provider_from_generation(GenerationProvider provider) {
    switch (provider) {
        case GenerationProvider::Gemini: return ChatProvider::Gemini;
        case GenerationProvider::OpenAI: return ChatProvider::OpenAI;
        case GenerationProvider::Meta: return ChatProvider::Meta;
    }
    return ChatProvider::Gemini;
}

inline constexpr ChatProvider effective_chat_provider(std::string_view chat_provider_setting,
                                                      GenerationProvider image_provider) {
    if (chat_provider_setting.empty()) {
        return chat_provider_from_generation(image_provider);
    }
    return chat_provider_from_string(chat_provider_setting);
}

inline constexpr const VoiceOption* find_voice_option(std::string_view id) {
    for (const auto& option : kVoiceOptions) {
        if (option.id == id) {
            return &option;
        }
    }
    return nullptr;
}

inline constexpr bool is_supported_voice(std::string_view id) {
    return id == "auto" || find_voice_option(id) != nullptr;
}

inline constexpr std::string_view default_voice_for_personality(std::string_view personality_id) {
    if (personality_id == "neutral") {
        return "Schedar";
    }
    if (personality_id == "friendly") {
        return "Achird";
    }
    if (personality_id == "tutor") {
        return "Charon";
    }
    if (personality_id == "detective") {
        return "Algenib";
    }
    if (personality_id == "philosopher") {
        return "Algieba";
    }
    if (personality_id == "zen") {
        return "Achernar";
    }
    if (personality_id == "mythic-oracle") {
        return "Enceladus";
    }
    if (personality_id == "roast-bot") {
        return "Fenrir";
    }
    if (personality_id == "word-game") {
        return "Sadachbia";
    }
    if (personality_id == "occams-razor") {
        return "Iapetus";
    }
    if (personality_id == "quanta") {
        return "Sadaltager";
    }
    if (personality_id == "prompt-smith") {
        return "Rasalgethi";
    }
    return "Kore";
}

inline constexpr std::string_view effective_voice_name(std::string_view voice_setting,
                                                       std::string_view personality_id) {
    if (!voice_setting.empty() && voice_setting != "auto") {
        return voice_setting;
    }
    return default_voice_for_personality(personality_id);
}

inline constexpr const std::array<ModelOption, 2>& supported_deepseek_chat_models() {
    return kDeepSeekChatModelOptions;
}

inline constexpr const std::array<ModelOption, 3>& supported_gemini_models() {
    return kGeminiModelOptions;
}

inline constexpr const std::array<ModelOption, 4>& supported_openai_models() {
    return kOpenAIModelOptions;
}

inline constexpr const std::array<ModelOption, 2>& supported_meta_models() {
    return kMetaModelOptions;
}

inline constexpr const std::array<ModelOption, 2>& supported_gemini_chat_models() {
    return kGeminiChatModelOptions;
}

inline constexpr const std::array<ModelOption, 2>& supported_openai_chat_models() {
    return kOpenAIChatModelOptions;
}

inline constexpr const std::array<ModelOption, 2>& supported_meta_chat_models() {
    return kMetaChatModelOptions;
}

inline constexpr const ModelOption* find_chat_model_option(GenerationProvider provider, std::string_view model) {
    if (provider == GenerationProvider::OpenAI) {
        for (const auto& option : kOpenAIChatModelOptions) {
            if (option.id == model) {
                return &option;
            }
        }
        return nullptr;
    }
    if (provider == GenerationProvider::Meta) {
        for (const auto& option : kMetaChatModelOptions) {
            if (option.id == model) {
                return &option;
            }
        }
        return nullptr;
    }
    for (const auto& option : kGeminiChatModelOptions) {
        if (option.id == model) {
            return &option;
        }
    }
    return nullptr;
}

inline constexpr bool is_supported_chat_model(GenerationProvider provider, std::string_view model) {
    return find_chat_model_option(provider, model) != nullptr;
}

inline constexpr const ModelOption* find_deepseek_chat_model_option(std::string_view model) {
    for (const auto& option : kDeepSeekChatModelOptions) {
        if (option.id == model) {
            return &option;
        }
    }
    return nullptr;
}

inline constexpr bool is_supported_deepseek_chat_model(std::string_view model) {
    return find_deepseek_chat_model_option(model) != nullptr;
}

inline constexpr std::string_view default_chat_model_for(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::Gemini: return kDefaultGeminiChatModel;
        case ChatProvider::OpenAI: return kDefaultOpenAIChatModel;
        case ChatProvider::Meta: return kDefaultMetaChatModel;
        case ChatProvider::DeepSeek: return kDefaultDeepSeekChatModel;
    }
    return kDefaultGeminiChatModel;
}

inline constexpr std::string_view default_chat_model_for(GenerationProvider provider) {
    switch (provider) {
        case GenerationProvider::Gemini:
            return kDefaultGeminiChatModel;
        case GenerationProvider::OpenAI:
            return kDefaultOpenAIChatModel;
        case GenerationProvider::Meta:
            return kDefaultMetaChatModel;
    }
    return kDefaultGeminiChatModel;
}

inline constexpr const ModelOption* find_model_option(GenerationProvider provider, std::string_view model) {
    if (provider == GenerationProvider::OpenAI) {
        for (const auto& option : kOpenAIModelOptions) {
            if (option.id == model) {
                return &option;
            }
        }
        return nullptr;
    }
    if (provider == GenerationProvider::Meta) {
        for (const auto& option : kMetaModelOptions) {
            if (option.id == model) {
                return &option;
            }
        }
        return nullptr;
    }

    for (const auto& option : kGeminiModelOptions) {
        if (option.id == model) {
            return &option;
        }
    }
    return nullptr;
}

inline constexpr bool is_supported_model(GenerationProvider provider, std::string_view model) {
    return find_model_option(provider, model) != nullptr;
}

inline constexpr std::string_view default_model_for(GenerationProvider provider) {
    switch (provider) {
        case GenerationProvider::Gemini:
            return kDefaultGeminiModel;
        case GenerationProvider::OpenAI:
            return kDefaultOpenAIModel;
        case GenerationProvider::Meta:
            return kDefaultMetaModel;
    }
    return kDefaultGeminiModel;
}

} // namespace app
