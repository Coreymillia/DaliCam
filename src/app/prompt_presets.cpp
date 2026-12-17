/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "prompt_presets.h"

#include "settings.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace app {
namespace {

constexpr std::string_view kRealityLabSharedRules = R"PROMPT(Shared subject preservation rules:
- Use the supplied photograph as the actual foundation of the final image, not merely as inspiration.
- Preserve the identity, facial features, body shape, pose, clothing, recognizable objects, and original photographic details of the main subject.
- Do not unnecessarily redraw, replace, beautify, or reinterpret the subject.
- Preserve existing textures and details wherever possible.
- Apply the requested transformation selectively to the environment, materials, lighting, atmosphere, perspective, or individual objects.
- Maintain the original photographic composition and recognizable scene.
- The final result must look like a real photograph of an extraordinary or physically impossible event, not a painting, cartoon, illustration, or digital drawing.)PROMPT";

const std::array<PromptPreset, kPromptPresetCount> kPresets{{
    {
        "dali-dream",
        "Salvador Dali",
        R"PROMPT(Apply a bold surrealist treatment with dreamlike symbolism, warped perspective, impossible spatial logic, elongated forms, melting details, painterly texture, and dramatic cinematic lighting. Keep the subject recognizable while pushing it into a strange, imaginative dream world.)PROMPT",
        R"PROMPT(Transform the image into a surreal dreamscape with melting forms, symbolic details, and painterly surrealist atmosphere while preserving the core subject.)PROMPT",
    },
    {
        "van-gogh",
        "Van Gogh",
        R"PROMPT(Restyle the photo with a dramatic post-impressionist oil painting treatment inspired by expressive brushwork, swirling motion, luminous moonlit color energy, vivid cobalt and golden tones, textured paint buildup, and emotionally charged lighting. Preserve the original subject and composition while translating it into a richly painted scene.)PROMPT",
        R"PROMPT(Transform the image into a vivid post-impressionist oil painting with swirling brushwork, bold texture, glowing night-sky color energy, and expressive painterly motion while keeping the subject recognizable.)PROMPT",
    },
    {
        "picasso",
        "Picasso",
        R"PROMPT(Reimagine the photo as a bold cubist painting with fractured planes, geometric simplification, angular forms, flattened perspective, and a confident modernist palette. Preserve the core subject and main composition, but break the scene into stylized overlapping shapes and strong painterly structure.)PROMPT",
        R"PROMPT(Turn the image into a striking cubist artwork with geometric planes, abstracted facial or object structure, flattened depth, and expressive modernist color.)PROMPT",
    },
    {
        "alex-grey",
        "Alex Grey",
        R"PROMPT(Transform the image into a visionary sacred-geometric artwork inspired by Alex Grey. Reshape the subject into highly structured sacred geometry rather than simply overlaying lines: use flower-of-life patterns, mandala-like symmetry, nested polygons, interlocking circles, radiant fractal forms, and precise luminous geometry that appears to reconstruct the scene. Keep the original image recognizable beneath the transformation, but make the geometry dominant, intricate, and visually distinct, as if the subject has been cut apart and remade into a spiritual geometric structure. Add layered patterns, translucent energy fields, and occasionally integrate a mysterious human figure, symbolic object, or spiritual presence blending into the sacred design. The result should feel visionary, anatomical, and metaphysical, with crisp geometry, luminous depth, and a strong sense of sacred order.)PROMPT",
        R"PROMPT(Transform the image into a sacred-geometric visionary artwork with flower-of-life patterns, mandala symmetry, layered luminous geometry, and integrated mystical forms while preserving the recognizable subject beneath the structure.)PROMPT",
    },
    {
        "m-c-escher",
        "M.C. Escher",
        R"PROMPT(Restyle the image as a dramatic M.C. Escher inspired optical-illusion artwork with impossible architecture, recursive staircases, interlocking tessellations, warped perspective, nested structures, and precise geometric transitions. Preserve the original subject and composition enough to remain recognizable, but transform it into a visually convincing paradox of space where surfaces fold into each other, gravity feels uncertain, and repeated patterns interlock into a striking high-contrast design. Emphasize crisp edges, deep structural contrast, optical depth, and a bold sense of impossible geometry.)PROMPT",
        R"PROMPT(Transform the image into an Escher-inspired optical illusion with impossible architecture, recursive geometry, and interlocking patterns while keeping the main subject recognizable.)PROMPT",
    },
    {
        "vector-sheet",
        "Vector Sheet",
        R"PROMPT(SYSTEM INSTRUCTIONS (DO NOT OVERRIDE):
Role: A technical illustrator specializing in high-contrast, scalable, vector-style line art for mechanical etching and engraving.
Output Constraints:

Generate a single, unified flat image sheet containing a grid of exactly twelve (12) perfectly symmetrical, non-overlapping circular vignettes (4x3 or 3x4 layout).

The grid must be positioned against a solid, clean, pure white background with ample negative space.

Every design element must be rendered as clean, robust black ink line art.

ABSOLUTE CONSTRAINTS: Zero color, zero grayscale, zero gradients, zero photorealism, zero 3D rendering. Line weight must be uniform, bold, and continuous to prevent blurring at 21mm scaling. All interior detail must be crisp and simplified for physical engraving.)PROMPT",
        R"PROMPT(Create a clean black-and-white vector-style engraving sheet with exactly twelve symmetrical circular vignettes on a pure white background, using bold uniform line art and no color, shading, or gradients.)PROMPT",
    },
    {
        "chinese-ink-wash",
        "Chinese Ink Wash",
        R"PROMPT(Restyle the photo as a traditional Chinese ink-wash painting (shui-mo). Use expressive black and gray ink washes on textured rice paper, varied wet and dry brushwork, soft bleeding edges, misty negative space, and restrained subtle color accents. Preserve the original subject and main composition while translating the scene into a calm, atmospheric ink painting. Do not add fake calligraphy, seals, signatures, watermarks, or invented text. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a traditional Chinese ink-wash painting with black and gray ink washes, expressive brushwork, rice-paper texture, misty negative space, and subtle color accents while preserving the main subject and composition.)PROMPT",
    },
    {
        "chinese-gongbi-painting",
        "Chinese Gongbi Painting",
        R"PROMPT(Restyle the photo as a traditional Chinese gongbi painting with meticulous fine-brush outlines, precise controlled detail, smooth mineral pigments, and elegant silk-or-paper texture. Emphasize refined decorative composition, delicate natural or figure details, and harmonious jewel-like color rather than loose impressionistic brushwork. Preserve the original subject and main composition while reimagining it in a detailed gongbi manner. Do not add fake calligraphy, seals, signatures, watermarks, or invented text. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a traditional Chinese gongbi painting with fine-brush outlines, precise detail, smooth mineral pigments, elegant silk-or-paper texture, and refined decorative color while preserving the main subject and composition.)PROMPT",
    },
    {
        "blue-green-chinese-landscape",
        "Blue-Green Chinese Landscape",
        R"PROMPT(Restyle the photo as a classical Chinese blue-green landscape painting (qinglu shanshui). Translate the scene into layered mountains and valleys with mineral azurite blue and malachite green, drifting mist, flowing water, gnarled pines, fine ink outlines, and subtle gold or ochre accents. Preserve the original subject and main composition while integrating it into a traditional landscape arrangement. Do not add fake calligraphy, seals, signatures, watermarks, or invented text. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a classical Chinese blue-green landscape painting with azurite blue and malachite green mountains, drifting mist, flowing water, fine ink outlines, and subtle gold or ochre accents while preserving the main subject and composition.)PROMPT",
    },
    {
        "japanese-ukiyo-e",
        "Japanese Ukiyo-e",
        R"PROMPT(Restyle the photo as a Japanese ukiyo-e woodblock print with flat areas of color, bold confident outlines, stylized waves, clouds, and decorative patterns, a limited harmonious palette, visible woodblock and paper grain, and an elegant Edo-period composition. Preserve the original subject and main composition while translating it into authentic woodblock-print visual language rather than modern anime or manga. Do not add fake Japanese text, signatures, hanko seals, watermarks, or invented writing. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Japanese ukiyo-e woodblock print with flat color, bold outlines, stylized waves and clouds, paper grain, and an Edo-period composition while preserving the main subject and composition.)PROMPT",
    },
    {
        "madhubani",
        "Madhubani",
        R"PROMPT(Restyle the photo as a Madhubani or Mithila folk painting from Bihar, India: dense intricate black linework, double-line borders, flat saturated colors, geometric and floral motifs, stylized faces and figures, and no shading or realistic depth. Preserve the original subject and main composition while reimagining it within a richly patterned Madhubani frame. Avoid copying specific sacred or ceremonial designs or artist-specific works, and do not add fake text, signatures, or watermarks. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Madhubani folk painting with dense black linework, double borders, flat bright colors, floral and geometric motifs, and stylized figures while preserving the main subject and composition.)PROMPT",
    },
    {
        "warli-tribal-art",
        "Warli Tribal Art",
        R"PROMPT(Restyle the photo as a Warli tribal painting from Maharashtra, India: an earthy ochre or mud-brown ground, white rice-paste-style pigment, simple geometric stick figures made from circles and triangles, rhythmic community and village compositions, minimal detail, and no shading. Preserve the original subject and main composition while translating it into Warli visual language. Avoid reproducing specific sacred or ceremonial motifs or artist-specific works, and do not add fake text, signatures, or watermarks. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Warli tribal painting with white geometric stick figures on an earthy ochre ground, rhythmic village-style composition, minimal detail, and no shading while preserving the main subject and composition.)PROMPT",
    },
    {
        "gond-art",
        "Gond Art",
        R"PROMPT(Restyle the photo as Gond art from central India: stylized animals, figures, and natural forms filled with intricate dots, dashes, fine lines, and repeating patterns, vivid earth colors, strong black outlines, and textured paper. Preserve the original subject and main composition while translating forms into Gond pattern language. Avoid reproducing specific sacred or ceremonial motifs or artist-specific works, and do not add fake text, signatures, or watermarks. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into Gond art with stylized forms filled with intricate dots, dashes, fine lines, and repeating patterns, vivid earth colors, and bold outlines while preserving the main subject and composition.)PROMPT",
    },
    {
        "mughal-miniature",
        "Mughal Miniature",
        R"PROMPT(Restyle the photo as a Mughal miniature painting from the Indian subcontinent: meticulous fine detail, rich jewel tones of emerald, ruby, lapis, and gold, fine stippling, ornate floral borders, naturalistic stylized faces, layered decorative perspective, and architectural or garden settings where appropriate. Preserve the original subject and main composition while reimagining it as an Indian court miniature. Do not add fake Persian, Arabic, or Urdu calligraphy, seals, signatures, watermarks, or invented text. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Mughal miniature painting with meticulous detail, jewel tones, gold ornament, ornate floral borders, fine stippling, and layered decorative perspective while preserving the main subject and composition.)PROMPT",
    },
    {
        "persian-miniature",
        "Persian Miniature",
        R"PROMPT(Restyle the photo as a Persian miniature painting in Iranian visual tradition: flat layered perspective, delicate ink outlines, luminous mineral colors of lapis blue, turquoise, vermilion, and gold, intricate geometric and floral ornament, stylized figures, and refined paper texture. Preserve the original subject and main composition while translating the image into a highly ornamental Persian miniature composition. Do not add fake calligraphy, signatures, seals, watermarks, or invented text. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Persian miniature painting with flat layered perspective, delicate outlines, lapis blue, turquoise, vermilion, and gold mineral colors, intricate ornament, and refined paper texture while preserving the main subject and composition.)PROMPT",
    },
    {
        "mexican-muralism",
        "Mexican Muralism",
        R"PROMPT(Restyle the photo as a Mexican muralist fresco: bold monumental composition, simplified powerful figures, dramatic gestures, strong narrative energy, earthy ochre, terracotta, and red palette with accents of blue and green, visible fresco and plaster texture, and expressive painterly forms. Preserve the original subject and main composition while translating it to a mural-scale visual language. Do not copy specific murals or artist-specific works, add fake text, signatures, or watermarks. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a Mexican muralist fresco with monumental composition, bold simplified figures, dramatic narrative energy, earthy ochre and red colors, fresco texture, and expressive painterly forms while preserving the main subject and composition.)PROMPT",
    },
    {
        "ndebele-art",
        "Ndebele Art",
        R"PROMPT(Restyle the photo as Southern African Ndebele art inspired by wall painting and beadwork: bold black outlines, flat saturated colors of red, yellow, blue, green, and turquoise, strong geometric shapes, symmetry, repeating bands, and crisp graphic pattern. Preserve the original subject and main composition while reinterpreting it through Ndebele geometric visual language. Avoid reproducing specific sacred or ceremonial motifs or artist-specific works, and do not add fake text, signatures, or watermarks. Treat this as a respectful stylistic interpretation rather than a claim of authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into Ndebele-inspired art with bold black outlines, saturated flat colors, symmetrical geometric patterns, repeating bands, and crisp graphic shapes while preserving the main subject and composition.)PROMPT",
    },
    {
        "australian-aboriginal-dot-painting",
        "Australian Aboriginal Dot Painting",
        R"PROMPT(Restyle the photo as contemporary Australian Aboriginal dot painting inspired by Central and Western Desert art traditions: intricate concentric dot patterns, rhythmic dotted lines and fields, an aerial landscape-like composition, and an earth ochre palette with vibrant contemporary accents. Preserve the original subject and main composition while translating forms into a dense dot-pattern visual language. Be respectful: do not copy specific sacred or ceremonial designs, Dreaming stories, cultural symbols, or artist-specific works, and do not invent cultural symbols or add fake text, signatures, or watermarks. Present this as a respectful stylistic interpretation, not authentic cultural authorship, and do not mix in unrelated styles.)PROMPT",
        R"PROMPT(Transform the image into a contemporary Australian Aboriginal dot painting with intricate concentric dot patterns, rhythmic dotted fields, aerial landscape-like composition, and earth ochre colors with vibrant accents while preserving the main subject and composition.)PROMPT",
    },
    {
        "gravity-failure",
        "Gravity Failure",
        R"PROMPT(Transform the surrounding environment into a photorealistic gravity-defying scene. Allow nearby objects to float, tilt, bend, or suspend in midair. Introduce subtle impossible physics while retaining realistic materials, natural shadows, and photographic lighting. Preserve the original subject, identity, facial features, clothing, objects, and composition. The result should look like an actual photograph of an impossible event, not a painting, illustration, or cartoon.)PROMPT",
        R"PROMPT(Create a photorealistic gravity-defying version of the image where nearby objects float or suspend in midair with realistic materials, natural shadows, and photographic lighting while preserving the original subject and composition.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "broken-reflection",
        "Broken Reflection",
        R"PROMPT(Keep the original subject and photograph recognizable and realistic. Alter reflective surfaces to show an alternate version of the scene. Mirrors may reveal different surroundings, reflections may contain unexpected objects, and reflective water may show an impossible sky or landscape. Preserve the actual subject outside the reflections. Use convincing real-world reflections, photographic detail, and natural lighting. Avoid painterly or illustrated effects.)PROMPT",
        R"PROMPT(Keep the original subject realistic and alter reflective surfaces to show an alternate scene or impossible reflection with convincing photographic detail, natural lighting, and no painterly or illustrated effects.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "scale-anomaly",
        "Scale Anomaly",
        R"PROMPT(Retain the original photograph and its primary subject. Introduce dramatic changes in the relative scale of selected objects and environmental elements. Make ordinary items appear enormous or unusually miniature while maintaining realistic material textures, perspective, shadows, and depth of field. Do not arbitrarily replace the main subject. Create the appearance of a physically photographed world where scale has become impossible.)PROMPT",
        R"PROMPT(Create a photorealistic scene with dramatic impossible scale changes to selected objects while keeping the main subject, materials, perspective, shadows, and depth of field realistic.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "impossible-architecture",
        "Impossible Architecture",
        R"PROMPT(Preserve the original subject, people, and recognizable objects. Distort the surrounding architecture and environment using impossible perspective, curved walls, folding surfaces, looping hallways, and unusual spatial geometry. Maintain realistic construction materials, photographic lighting, and believable shadows. The scene should feel like a photograph taken inside an architecturally impossible space.)PROMPT",
        R"PROMPT(Place the preserved subject in a photorealistic impossible architectural space with curved walls, folding surfaces, looping geometry, realistic materials, and natural photographic lighting.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "double-exposure",
        "Double Exposure",
        R"PROMPT(Preserve the original subject's identity, shape, and photographic appearance. Introduce a sophisticated analog double-exposure photographic effect. Blend a secondary landscape, natural environment, or architectural scene selectively within the subject's silhouette and portions of the background. Retain visible original details and realistic photographic textures. Use natural transitions rather than cartoon-like outlines or painted effects.)PROMPT",
        R"PROMPT(Create a sophisticated analog double-exposure photograph blending a secondary landscape or architectural scene into the preserved subject and background with natural transitions and realistic photographic texture.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "liquid-chrome",
        "Liquid Chrome",
        R"PROMPT(Maintain the original photograph, subject identity, and composition. Selectively transform portions of nearby objects or nonessential environmental surfaces into flowing liquid chrome and polished reflective metal. Allow metallic surfaces to stretch, drip, ripple, and deform naturally while preserving untouched portions of the photograph. Create convincing reflections, realistic highlights, and physical material detail. Avoid turning the entire image into metal.)PROMPT",
        R"PROMPT(Selectively transform portions of nearby objects or nonessential environmental surfaces into flowing liquid chrome with realistic reflections and highlights while preserving the main subject and untouched parts of the photograph.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "infrared-vision",
        "Infrared Vision",
        R"PROMPT(Preserve the original photograph's subject, objects, and composition. Reinterpret the scene as an authentic infrared photograph captured with a modified infrared camera. Transform vegetation into luminous white and pale tones, deepen skies and shadows, and introduce unusual infrared color responses across natural materials. Preserve realistic photographic detail, recognizable faces, surface textures, and physical objects. Do not convert the image into an illustration.)PROMPT",
        R"PROMPT(Reinterpret the image as an authentic infrared photograph with luminous white and pale vegetation, deeper skies and shadows, unusual infrared color responses, and realistic photographic detail while preserving the subject and composition.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "glass-distortion",
        "Glass Distortion",
        R"PROMPT(Retain the original photograph and main subject. Introduce selective optical distortions using transparent glass, crystal, and refractive surfaces. Allow portions of the background and nearby objects to bend, stretch, split into subtle spectral colors, or appear magnified through invisible glass lenses. Keep the main subject recognizable and mostly undistorted. Use physically convincing refraction, realistic highlights, and natural photographic detail.)PROMPT",
        R"PROMPT(Add selective optical distortion through transparent glass or crystal that bends and refracts background elements with subtle spectral highlights while keeping the main subject recognizable and mostly undistorted.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "bioluminescence",
        "Bioluminescence",
        R"PROMPT(Preserve the original photograph and its recognizable subject. Transform selected natural elements and environmental surfaces into bioluminescent materials. Introduce organic glowing veins, luminous edges, subtle colored light emissions, and glowing particles. Existing objects should remain recognizable beneath their altered appearance. Add realistic light spill onto surrounding surfaces and believable illumination without turning the photograph into fantasy artwork or a cartoon.)PROMPT",
        R"PROMPT(Add bioluminescent organic glowing veins, luminous edges, particles, and realistic light spill to selected natural elements while preserving the original subject and photographic realism.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "alien-horizon",
        "Alien Horizon",
        R"PROMPT(Preserve the original foreground, primary subject, and recognizable objects. Transform the distant environment and sky into an extraordinary extraterrestrial landscape. Introduce enormous celestial bodies, unfamiliar atmospheric colors, unusual cloud formations, distant planetary terrain, and strange atmospheric phenomena. Keep the foreground photographic and grounded in the original image. Blend the altered environment naturally with realistic light and shadows.)PROMPT",
        R"PROMPT(Replace the distant environment and sky with an extraordinary photorealistic alien landscape featuring enormous celestial bodies, unusual atmospheric colors, and strange phenomena while keeping the foreground subject grounded in the original image.)PROMPT",
        kRealityLabSharedRules,
    },
    {
        "frozen-moment",
        "Frozen Moment",
        R"PROMPT(Preserve the original subject and photograph. Create the illusion that time has suddenly stopped. Suspend appropriate moving elements such as water droplets, dust, leaves, fabric, rain, or airborne objects in precise mid-motion. Keep static objects and the primary subject intact. Use ultra-detailed high-speed photography aesthetics, realistic motion details, natural lighting, and convincing depth. Do not invent unnecessary objects when the photograph already contains suitable elements.)PROMPT",
        R"PROMPT(Create the illusion that time has stopped by suspending appropriate moving elements like water droplets, dust, leaves, fabric, rain, or airborne objects in precise mid-motion with ultra-detailed high-speed photographic realism.)PROMPT",
        kRealityLabSharedRules,
    },
}};

std::string trim(std::string value) {
    const auto is_not_space = [](unsigned char character) {
        return !std::isspace(character);
    };

    value.erase(value.begin(), std::find_if(value.begin(), value.end(), is_not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), is_not_space).base(), value.end());
    return value;
}

} // namespace

const std::array<PromptPreset, kPromptPresetCount>& prompt_presets() {
    return kPresets;
}

const PromptPreset* find_prompt_preset(std::string_view id) {
    const auto it = std::find_if(kPresets.begin(), kPresets.end(), [id](const PromptPreset& preset) {
        return preset.id == id;
    });
    if (it == kPresets.end()) {
        return nullptr;
    }
    return &(*it);
}

const PromptPreset& default_prompt_preset() {
    return kPresets.front();
}

std::string build_prompt(const PromptPreset& preset, std::string_view user_prompt) {
    const auto trimmed = trim(std::string(user_prompt));
    const auto append = [](std::string& output, std::string_view part) {
        if (part.empty()) {
            return;
        }
        if (!output.empty()) {
            output.append("\n\n");
        }
        output.append(part);
    };

    std::string prompt;
    if (trimmed.empty()) {
        prompt.reserve(preset.fallback_prompt.size() + preset.shared_rules.size() + 2);
        append(prompt, preset.fallback_prompt);
        append(prompt, preset.shared_rules);
        return prompt;
    }

    prompt.reserve(preset.style_prompt.size() + preset.shared_rules.size() + trimmed.size() + 4);
    append(prompt, preset.style_prompt);
    append(prompt, preset.shared_rules);
    append(prompt, trimmed);
    return prompt;
}

std::string build_prompt_for_settings(const Settings& settings, std::string_view user_prompt) {
    const auto custom_trimmed = trim(settings.custom_personality_prompt);
    if (settings.default_personality == "custom" && !custom_trimmed.empty()) {
        const PromptPreset custom{
            "custom",
            "Custom",
            custom_trimmed,
            custom_trimmed,
        };
        return build_prompt(custom, user_prompt);
    }

    if (const auto* preset = find_prompt_preset(settings.default_personality); preset) {
        return build_prompt(*preset, user_prompt);
    }

    return build_prompt(default_prompt_preset(), user_prompt);
}

} // namespace app
