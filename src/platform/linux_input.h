#pragma once

#include "lvgl.h"

#include <cstddef>
#include <cstdint>

namespace platform {

constexpr size_t kNavKeyCount = 5;
constexpr uint32_t kSpecialKeyBase = 0x200000U;
constexpr uint32_t kKeyPrintScreen = kSpecialKeyBase | 18U;
constexpr uint32_t kKeyHelp = kSpecialKeyBase | 19U;
constexpr uint32_t kKeyVolumeDown = kSpecialKeyBase | 20U;
constexpr uint32_t kKeyVolumeUp = kSpecialKeyBase | 21U;
constexpr uint32_t kKeyPageUp = kSpecialKeyBase | 22U;
constexpr uint32_t kKeyPageDown = kSpecialKeyBase | 23U;
constexpr uint32_t kKeyMic = kSpecialKeyBase | 24U;
constexpr uint32_t kKeyWebUiQr = kSpecialKeyBase | 25U;
constexpr uint32_t kKeyCapture = kSpecialKeyBase | 26U;
constexpr uint32_t kKeyChatbot = kSpecialKeyBase | 27U;
constexpr uint32_t kKeySettings = kSpecialKeyBase | 28U;
constexpr uint32_t kKeyAiGallery = kSpecialKeyBase | 29U;
constexpr uint32_t kKeyCaptureGallery = kSpecialKeyBase | 30U;
constexpr uint32_t kKeyGames = kSpecialKeyBase | 31U;
constexpr uint32_t kKeyWordGames = kSpecialKeyBase | 32U;
constexpr uint32_t kKeyCopy = kSpecialKeyBase | 33U;
constexpr uint32_t kKeyPaste = kSpecialKeyBase | 34U;
constexpr uint32_t kKeyClearPrompt = kSpecialKeyBase | 35U;
constexpr uint32_t kKeyScreensaver = kSpecialKeyBase | 36U;
constexpr uint32_t kKeyReadMode = kSpecialKeyBase | 37U;
constexpr uint32_t kKeyChatFontSmaller = kSpecialKeyBase | 38U;
constexpr uint32_t kKeyChatFontLarger = kSpecialKeyBase | 39U;
constexpr uint32_t kKeyAutoBot = kSpecialKeyBase | 40U;

using KeyReleaseListener = void (*)(uint32_t key, const char* key_name, void* user_data);
using KeyRepeatListener = bool (*)(uint32_t key, void* user_data);
using GlobalKeyListener = bool (*)(uint32_t key,
                                   const char* key_name,
                                   bool long_pressed,
                                   void* user_data);

void init_key_input(lv_display_t* display);
void attach_key_router(lv_indev_t* indev);
void set_nav_shortcut_mode(bool enabled);
void register_nav_button(size_t index, lv_obj_t* button);
void unregister_nav_button(size_t index, lv_obj_t* button);
void set_key_release_listener(KeyReleaseListener listener, void* user_data);
void clear_key_release_listener(KeyReleaseListener listener, void* user_data);
void set_key_repeat_listener(KeyRepeatListener listener, void* user_data);
void clear_key_repeat_listener(KeyRepeatListener listener, void* user_data);
void set_global_key_listener(GlobalKeyListener listener, void* user_data);
void clear_global_key_listener(GlobalKeyListener listener, void* user_data);
const char* describe_key(uint32_t key);

} // namespace platform
